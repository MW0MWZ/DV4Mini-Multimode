/*
 * dv4flash - identify, back up and flash a DV4mini USB stick.
 *
 * Copyright (C) 2026 MW0MWZ
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * Protocol (stock app and vendor bootloader, USB CDC serial):
 *   frame        71 FE 39 1D, cmd (bit 7 = length bit 8), length low byte, payload
 *   stick->host  frames with a payload end in an XOR of every preceding byte
 *   host->stick  no check byte
 *
 * Flashing (driven by the bootloader):
 *   app cmd 11          app requests the bootloader and resets
 *   host cmd 5, cmd 17  connect handshake (status, then 4 random bytes)
 *   stick cmd 12        request for the page at a 32-bit LE address (0x8000xxxx)
 *   host 13/14/15|16    522-byte page: addr BE32, image length BE32,
 *                       512 bytes of image from addr - 0x80004000 (0xFF padded),
 *                       CRC-16/X.25 over the first 520 bytes, low byte first;
 *                       split 200 + 200 + 122, the last page ends with 16
 *   host cmd 7          after the last page: the bootloader keeps asking
 *                       for the next page until polled with command 7,
 *                       then starts the app (the stick re-enumerates)
 *   stick cmd 10        text message (the stock app sends one too)
 *
 * Safety rules (never relaxed by any option):
 *   - never send page data for an address outside the application image
 *     (bootloader 0x80000000-0x80003FFF and unit data 0x8000FFF6-0x8000FFFF
 *     are never served),
 *   - images larger than 49,142 bytes are refused,
 *   - command 11 is only sent to a stick that identified itself.
 */
#define _DEFAULT_SOURCE
#define __USE_MINGW_ANSI_STDIO 1       /* %zu on Windows */
#include <errno.h>
#include <getopt.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "os.h"

#ifndef TOOL_VERSION
#define TOOL_VERSION   "dev"           /* releases pass the tag */
#endif

#define APP_BASE       0x80004000u
#define APP_MAX        49142u          /* 0x80004000..0x8000FFF5 */
#define FW_PAGE      512u
#define PAGE_FRAME     522u            /* 4 addr + 4 len + 512 data + 2 crc */
#define NUM_PAGES      ((APP_MAX + FW_PAGE - 1u) / FW_PAGE)

#define CMD_STATUS     5
#define CMD_RX_POLL    7
#define CMD_BOOT_MSG   10
#define CMD_BOOTLOADER 11
#define CMD_REQUEST    12
#define CMD_PAGE_A     13
#define CMD_PAGE_B     14
#define CMD_PAGE_C     15
#define CMD_PAGE_LAST  16
#define CMD_AUTH       17
#define CMD_VERSION    18

#define MAX_PAYLOAD    511u            /* 9-bit length field */

enum dev_kind { DEV_UNKNOWN, DEV_BOOTLOADER, DEV_STOCK, DEV_MMDVM };

static const char *kind_name[] = {
	"unknown / no answer", "vendor bootloader", "stock DV4mini firmware",
	"MMDVM firmware"
};

static int verbose;
#define interrupted os_interrupted
#define now_s       os_now
#define sleep_ms    os_sleep_ms

/* ------------------------------------------------------------------ util */

static void die(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	fputs("dv4flash: ", stderr);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	exit(1);
}

static double t_start;

/* Verbose log, each line stamped with seconds since the tool started. */
static void vlog(const char *fmt, ...)
{
	va_list ap;
	if (!verbose)
		return;
	fprintf(stderr, "%8.3f ", now_s() - t_start);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
}

static void hexdump(FILE *f, const char *pfx, const uint8_t *p, size_t n)
{
	size_t i;
	for (i = 0; i < n; i++) {
		if (i % 16 == 0)
			fprintf(f, "%s%s%04zx:", i ? "\n" : "", pfx, i);
		fprintf(f, " %02x", p[i]);
	}
	fputc('\n', f);
}

/* CRC-16/X.25: reflected poly 0x1021 (0x8408), init 0xFFFF, xorout 0xFFFF */
static uint16_t crc16_x25(const uint8_t *p, size_t n)
{
	uint16_t crc = 0xFFFF;
	size_t i;
	int b;
	for (i = 0; i < n; i++) {
		crc ^= p[i];
		for (b = 0; b < 8; b++)
			crc = (crc & 1u) ? (uint16_t)((crc >> 1) ^ 0x8408u)
					 : (uint16_t)(crc >> 1);
	}
	return (uint16_t)~crc;
}

/* ---------------------------------------------------------------- serial */

struct port {
	struct os_serial *s;
	char path[64];
	uint8_t rx[4096];
	size_t rxn;
	int gone;                          /* read error / EOF: device left */
};

static int port_open(struct port *pt, const char *path)
{
	if ((pt->s = os_serial_open(path)) == NULL)
		return -1;
	snprintf(pt->path, sizeof(pt->path), "%s", path);
	pt->rxn = 0;
	pt->gone = 0;
	return 0;
}

static void port_close(struct port *pt)
{
	os_serial_close(pt->s);
	pt->s = NULL;
	pt->rxn = 0;
}

static int port_write(struct port *pt, const uint8_t *p, size_t n)
{
	int r = os_serial_write(pt->s, p, n, 2000);
	if (r == -2)
		pt->gone = 1;
	return r < 0 ? -1 : 0;
}

/* Read whatever arrives within timeout_ms into the buffer.
 * Returns 1 if bytes arrived, 0 on timeout, -1 if the device has gone. */
static int port_fill(struct port *pt, int timeout_ms)
{
	int r;

	if (pt->gone)
		return -1;
	if (pt->rxn >= sizeof(pt->rx)) {   /* never expected: drop the oldest half */
		memmove(pt->rx, pt->rx + sizeof(pt->rx) / 2, sizeof(pt->rx) / 2);
		pt->rxn = sizeof(pt->rx) / 2;
	}
	r = os_serial_read(pt->s, pt->rx + pt->rxn, sizeof(pt->rx) - pt->rxn,
			   timeout_ms);
	if (r > 0) {
		pt->rxn += (size_t)r;
		return 1;
	}
	if (r < 0) {
		pt->gone = 1;
		return -1;
	}
	return 0;
}

static void rx_consume(struct port *pt, size_t n)
{
	memmove(pt->rx, pt->rx + n, pt->rxn - n);
	pt->rxn -= n;
}

/* ------------------------------------------------------------ stock frames */

static const uint8_t HDR[4] = { 0x71, 0xFE, 0x39, 0x1D };

static int send_stock(struct port *pt, unsigned cmd, const uint8_t *pl,
		      size_t len)
{
	uint8_t f[6 + MAX_PAYLOAD];
	if (len > MAX_PAYLOAD || cmd > 0x7F)
		return -1;
	memcpy(f, HDR, 4);
	f[4] = (uint8_t)(cmd | ((len & 0x100u) ? 0x80u : 0u));
	f[5] = (uint8_t)(len & 0xFFu);
	if (len)
		memcpy(f + 6, pl, len);
	vlog("  > cmd %u len %zu\n", cmd, len);
	return port_write(pt, f, 6 + len);
}

struct frame {
	unsigned cmd;
	size_t len;
	uint8_t pl[MAX_PAYLOAD];
};

static unsigned bad_xor;

/* Take one complete, checked stock frame from the buffer if there is one. */
static int parse_stock(struct port *pt, struct frame *fr)
{
	for (;;) {
		size_t i, need, len;
		uint8_t x;

		for (i = 0; i + 4 <= pt->rxn; i++)
			if (memcmp(pt->rx + i, HDR, 4) == 0)
				break;
		if (i + 4 > pt->rxn) {         /* keep a possible partial header */
			size_t keep = pt->rxn < 3 ? pt->rxn : 3;
			rx_consume(pt, pt->rxn - keep);
			return 0;
		}
		if (i)
			rx_consume(pt, i);
		if (pt->rxn < 6)
			return 0;
		len = pt->rx[5] | ((pt->rx[4] & 0x80u) ? 0x100u : 0u);
		need = 6 + len + (len ? 1 : 0);
		if (pt->rxn < need)
			return 0;
		if (len) {
			x = 0;
			for (i = 0; i < 6 + len; i++)
				x ^= pt->rx[i];
			if (x != pt->rx[6 + len]) {
				bad_xor++;
				vlog("  < bad XOR (cmd %u len %zu), dropped\n",
				     pt->rx[4] & 0x7Fu, len);
				rx_consume(pt, 1);
				continue;
			}
		}
		fr->cmd = pt->rx[4] & 0x7Fu;
		fr->len = len;
		memcpy(fr->pl, pt->rx + 6, len);
		rx_consume(pt, need);
		vlog("  < cmd %u len %zu\n", fr->cmd, fr->len);
		return 1;
	}
}

/* Wait up to timeout_ms for any stock frame. 1 = frame, 0 = timeout, -1 = gone */
static int recv_stock(struct port *pt, struct frame *fr, int timeout_ms)
{
	double end = now_s() + timeout_ms / 1000.0;
	for (;;) {
		int left, r;
		if (parse_stock(pt, fr))
			return 1;
		if (interrupted)
			return 0;
		left = (int)((end - now_s()) * 1000.0);
		if (left <= 0)
			return 0;
		r = port_fill(pt, left > 100 ? 100 : left);
		if (r < 0)
			return -1;
	}
}

/* ------------------------------------------------------- identification */

struct ident {
	enum dev_kind kind;
	char version[256];
};

static void printable(char *dst, size_t dsz, const uint8_t *p, size_t n)
{
	size_t i, o = 0;
	for (i = 0; i < n && o + 1 < dsz; i++)
		if (p[i] >= 0x20 && p[i] < 0x7F)
			dst[o++] = (char)p[i];
	dst[o] = 0;
}

/* Only a page request marks the bootloader: the stock app also sends
 * command 10 text ("set 70m band") when it starts. */
static int is_boot_frame(const struct frame *fr)
{
	return fr->cmd == CMD_REQUEST;
}

/* Collect frames for ms; returns 1 if a bootloader frame was seen. */
static int listen_for_boot(struct port *pt, int ms)
{
	struct frame fr;
	double end = now_s() + ms / 1000.0;
	int left;
	while ((left = (int)((end - now_s()) * 1000.0)) > 0) {
		int r = recv_stock(pt, &fr, left);
		if (r < 0)
			return -1;
		if (r == 1 && fr.cmd == CMD_BOOT_MSG) {
			char t[MAX_PAYLOAD + 1];
			printable(t, sizeof(t), fr.pl, fr.len);
			fprintf(stderr, "stick says: %s\n", t);
		}
		if (r == 1 && is_boot_frame(&fr))
			return 1;
	}
	return 0;
}

/* MMDVM GET_VERSION: E0 03 00; the reply is E0 len 00 proto text... */
static int probe_mmdvm(struct port *pt, struct ident *id)
{
	static const uint8_t q[3] = { 0xE0, 0x03, 0x00 };
	double end;

	pt->rxn = 0;
	vlog("  > MMDVM GET_VERSION\n");
	if (port_write(pt, q, sizeof(q)) < 0)
		return -1;
	end = now_s() + 0.6;
	while (now_s() < end) {
		size_t i;
		if (port_fill(pt, 50) < 0)
			return -1;
		for (i = 0; i + 3 <= pt->rxn; i++) {
			size_t l = pt->rx[i + 1];
			if (pt->rx[i] != 0xE0 || pt->rx[i + 2] != 0x00 || l < 4)
				continue;
			if (i + l > pt->rxn)
				break;         /* wait for the rest */
			printable(id->version, sizeof(id->version),
				  pt->rx + i + 4, l - 4);
			pt->rxn = 0;
			return 1;
		}
	}
	return 0;
}

static int identify(struct port *pt, struct ident *id)
{
	struct frame fr;
	double end;
	int r;

	memset(id, 0, sizeof(*id));

	/* 1. Listen only: the bootloader repeats command 12 about every 0.7 s. */
	r = listen_for_boot(pt, 1600);
	if (r < 0)
		return -1;
	if (r == 1) {
		id->kind = DEV_BOOTLOADER;
		return 0;
	}

	/* 2. MMDVM GET_VERSION (our firmware). */
	r = probe_mmdvm(pt, id);
	if (r < 0)
		return -1;
	if (r == 1) {
		id->kind = DEV_MMDVM;
		return 0;
	}

	/* 3. Stock command 18: version. */
	pt->rxn = 0;
	if (send_stock(pt, CMD_VERSION, NULL, 0) < 0)
		return -1;
	end = now_s() + 1.0;
	while (now_s() < end) {
		r = recv_stock(pt, &fr, (int)((end - now_s()) * 1000.0) + 1);
		if (r < 0)
			return -1;
		if (r == 0)
			break;
		if (is_boot_frame(&fr)) {
			id->kind = DEV_BOOTLOADER;
			return 0;
		}
		if (fr.cmd == CMD_VERSION) {
			printable(id->version, sizeof(id->version), fr.pl, fr.len);
			id->kind = DEV_STOCK;
			return 0;
		}
	}

	/* 4. Command 5 answered but not 18: possibly a quiet bootloader.
	 *    Do the vendor handshake and wait for a page request. */
	pt->rxn = 0;
	if (send_stock(pt, CMD_STATUS, NULL, 0) < 0)
		return -1;
	end = now_s() + 1.0;
	while (now_s() < end) {
		r = recv_stock(pt, &fr, (int)((end - now_s()) * 1000.0) + 1);
		if (r <= 0)
			break;
		if (is_boot_frame(&fr) || fr.cmd == CMD_STATUS) {
			uint8_t rnd[4];
			unsigned i;
			for (i = 0; i < 4; i++)
				rnd[i] = (uint8_t)rand();
			if (send_stock(pt, CMD_AUTH, rnd, 4) < 0)
				return -1;
			r = listen_for_boot(pt, 2000);
			if (r < 0)
				return -1;
			if (r == 1)
				id->kind = DEV_BOOTLOADER;
			return 0;
		}
	}
	id->kind = DEV_UNKNOWN;
	return 0;
}

/* ------------------------------------------------------ USB re-enumeration */

/* After a reset: wait for the old device to go, then for the stick to
 * come back. Returns 0 with the port open, -1 on timeout. */
static int reopen_after_reset(struct port *pt, const char *orig)
{
	char path[64];
	double end;

	port_close(pt);
	if (os_is_usb_serial(orig)) {
		end = now_s() + 5.0;
		while (now_s() < end && os_device_present(orig) && !interrupted)
			sleep_ms(50);
	}
	end = now_s() + 20.0;
	while (now_s() < end && !interrupted) {
		if (os_find_stick(orig, path, sizeof(path))) {
			sleep_ms(500);   /* let udev finish */
			if (port_open(pt, path) == 0) {
				if (strcmp(path, orig) != 0)
					fprintf(stderr, "warning: the stick came back "
						"as %s, not %s; replug it before "
						"starting MMDVMHost\n", path, orig);
				return 0;
			}
		}
		sleep_ms(200);
	}
	return -1;
}

/* ------------------------------------------------------------------ image */

struct image {
	uint8_t data[APP_MAX];
	size_t len;
};

static void load_image(struct image *img, const char *file)
{
	FILE *f = fopen(file, "rb");
	size_t i, n;
	int c;

	if (!f)
		die("cannot open %s: %s", file, strerror(errno));
	n = fread(img->data, 1, sizeof(img->data), f);
	c = fgetc(f);
	fclose(f);
	if (c != EOF)
		die("%s is larger than %u bytes: refused (it would reach the "
		    "per-unit data at 0x8000FFF6)", file, APP_MAX);
	if (n == 0)
		die("%s is empty", file);
	for (i = 0; i < n && img->data[i] == 0xFF; i++)
		;
	if (i == n)
		die("%s is all 0xFF: refused", file);
	img->len = n;
}

/* -------------------------------------------------------------- flashing */

static int handshake(struct port *pt)
{
	struct frame fr;
	uint8_t rnd[4];
	unsigned i;
	double end;
	int r, got = 0;

	if (send_stock(pt, CMD_STATUS, NULL, 0) < 0)
		return -1;
	end = now_s() + 2.0;
	while (!got && now_s() < end) {
		r = recv_stock(pt, &fr, (int)((end - now_s()) * 1000.0) + 1);
		if (r < 0)
			return -1;
		if (r == 0)
			break;
		if (fr.cmd == CMD_STATUS || is_boot_frame(&fr))
			got = 1;
	}
	if (!got)
		fprintf(stderr, "warning: no status reply from the bootloader\n");
	for (i = 0; i < 4; i++)
		rnd[i] = (uint8_t)rand();
	return send_stock(pt, CMD_AUTH, rnd, 4);
}

static int send_page(struct port *pt, const struct image *img, uint32_t addr,
		     int last)
{
	uint8_t pg[PAGE_FRAME];
	uint32_t off = addr - APP_BASE;
	size_t n = img->len - off < FW_PAGE ? img->len - off : FW_PAGE;
	uint16_t crc;

	pg[0] = (uint8_t)(addr >> 24);
	pg[1] = (uint8_t)(addr >> 16);
	pg[2] = (uint8_t)(addr >> 8);
	pg[3] = (uint8_t)addr;
	pg[4] = (uint8_t)(img->len >> 24);
	pg[5] = (uint8_t)(img->len >> 16);
	pg[6] = (uint8_t)(img->len >> 8);
	pg[7] = (uint8_t)img->len;
	memset(pg + 8, 0x00, FW_PAGE);     /* the vendor pads with zeros */
	memcpy(pg + 8, img->data + off, n);
	crc = crc16_x25(pg, 520);
	pg[520] = (uint8_t)(crc & 0xFF);
	pg[521] = (uint8_t)(crc >> 8);

	if (send_stock(pt, CMD_PAGE_A, pg, 200) < 0 ||
	    send_stock(pt, CMD_PAGE_B, pg + 200, 200) < 0 ||
	    send_stock(pt, last ? CMD_PAGE_LAST : CMD_PAGE_C, pg + 400, 122) < 0)
		return -1;
	return 0;
}

/* Answer the bootloader's page requests until the last page is taken, then
 * wait for the bootloader to start the app (the stick disconnects).
 *
 * Seen on the stick (2026-12-10): after the last page (command 16) the
 * bootloader goes on asking for the next page, past the image, for some
 * seconds, then restarts into the app. The vendor tool does not answer
 * those requests either. Returns 0 once the stick has disconnected after
 * the last page, -1 otherwise. */
static int serve_pages(struct port *pt, const struct image *img)
{
	unsigned npages = (unsigned)((img->len + FW_PAGE - 1) / FW_PAGE);
	unsigned char sent[NUM_PAGES];
	unsigned nsent = 0, ignored = 0, past_end = 0;
	double last_req = now_s(), last_done = 0, last_poll = 0;
	struct frame fr;

	memset(sent, 0, sizeof(sent));
	for (;;) {
		int r = recv_stock(pt, &fr, 200);
		if (interrupted)
			return -1;
		if (r < 0) {
			if (last_done > 0) {
				vlog("stick disconnected %.1f s after the last "
				     "page\n", now_s() - last_done);
				return 0;      /* restarting into the app */
			}
			fprintf(stderr, "\nstick disconnected during flashing\n");
			return -1;
		}
		/* After the last page the bootloader starts the app only when the
		 * host polls it with command 7, as the vendor driver does all the
		 * time (seen on the stick 2026-12-10: command 5 did nothing; the
		 * stick disconnected 0.8 s after command 7). Poll once a second. */
		if (last_done > 0 && now_s() - last_poll >= 1.0) {
			vlog("polling with command 7\n");
			if (send_stock(pt, CMD_RX_POLL, NULL, 0) < 0 && pt->gone)
				return 0;
			last_poll = now_s();
		}
		if (last_done > 0 && now_s() - last_done > 60.0) {
			fprintf(stderr, "\nall pages were taken but the bootloader "
				"has not restarted after 60 s\n");
			return -1;
		}
		if (r == 0) {
			if (last_done == 0 && now_s() - last_req > 15.0) {
				fprintf(stderr, "\nno page request for 15 s\n");
				return -1;
			}
			continue;
		}
		if (fr.cmd == CMD_BOOT_MSG) {
			char t[MAX_PAYLOAD + 1];
			printable(t, sizeof(t), fr.pl, fr.len);
			fprintf(stderr, "\nstick says: %s\n", t);
			continue;
		}
		if (fr.cmd != CMD_REQUEST || fr.len < 4)
			continue;

		uint32_t addr = (uint32_t)fr.pl[0] | (uint32_t)fr.pl[1] << 8 |
				(uint32_t)fr.pl[2] << 16 | (uint32_t)fr.pl[3] << 24;
		last_req = now_s();
		if (last_done > 0 &&
		    addr == APP_BASE + (uint32_t)npages * FW_PAGE) {
			if (!past_end++)
				fprintf(stderr, "\nlast page taken; waiting for the "
					"bootloader to start the app...");
			vlog("request past the end (0x%08X), not answered\n",
			     addr);
			continue;
		}
		if (addr < APP_BASE || addr - APP_BASE >= img->len ||
		    (addr - APP_BASE) % FW_PAGE != 0) {
			fprintf(stderr, "\nignoring request for 0x%08X (outside "
				"the image)\n", addr);
			if (++ignored > 20) {
				fprintf(stderr, "too many requests outside the "
					"image: stopping\n");
				return -1;
			}
			continue;
		}
		unsigned idx = (addr - APP_BASE) / FW_PAGE;
		int last = idx == npages - 1;
		if (last && nsent < npages - 1 && !sent[idx])
			fprintf(stderr, "\nwarning: last page requested after "
				"%u of %u pages\n", nsent, npages);
		if (send_page(pt, img, addr, last) < 0) {
			fprintf(stderr, "\nwrite to the stick failed\n");
			return -1;
		}
		if (!sent[idx]) {
			sent[idx] = 1;
			nsent++;
		}
		fprintf(stderr, "\rpage %u/%u  0x%08X", nsent, npages, addr);
		if (last) {
			last_done = now_s();
			last_poll = last_done;     /* first poll 1 s later */
		}
	}
}

static int confirm(const char *what, int assume_yes)
{
	char line[16];
	if (assume_yes)
		return 1;
	fprintf(stderr, "%s\nType YES to continue: ", what);
	if (!fgets(line, sizeof(line), stdin))
		return 0;
	return strcmp(line, "YES\n") == 0;
}

static int cmd_flash(struct port *pt, const char *dev, const char *file,
		     int assume_yes)
{
	static struct image img;
	struct ident id;
	char prompt[512];

	load_image(&img, file);
	printf("image: %s, %zu bytes, %zu pages (0x%08X-0x%08zX)\n", file,
	       img.len, (img.len + FW_PAGE - 1) / FW_PAGE, APP_BASE,
	       APP_BASE + img.len - 1);

	if (identify(pt, &id) < 0)
		die("lost the stick while identifying it");
	printf("stick: %s%s%s\n", kind_name[id.kind],
	       id.version[0] ? ", " : "", id.version);

	if (id.kind == DEV_UNKNOWN)
		die("the stick did not identify itself: only read-only probes were sent");

	if (id.kind != DEV_BOOTLOADER) {
		snprintf(prompt, sizeof(prompt),
			 "The stick will restart into its bootloader and the "
			 "current firmware will be replaced by %s.", file);
		if (!confirm(prompt, assume_yes))
			die("cancelled: nothing sent");
		if (send_stock(pt, CMD_BOOTLOADER, NULL, 0) < 0)
			die("could not send the bootloader request");
		printf("waiting for the bootloader...\n");
		if (reopen_after_reset(pt, dev) < 0)
			die("the stick did not come back. If it is in the "
			    "bootloader, run this command again");
	} else if (!confirm("The stick is already in its bootloader and will "
			    "be flashed.", assume_yes)) {
		die("cancelled: nothing sent");
	}

	if (handshake(pt) < 0)
		die("lost the stick during the bootloader handshake");
	if (serve_pages(pt, &img) < 0)
		die("flashing did not finish. If the stick is still in its "
		    "bootloader, run this command again to recover");
	printf("\nthe bootloader restarted; waiting for the stick...\n");

	if (reopen_after_reset(pt, dev) < 0)
		die("the stick did not come back after flashing");
	if (identify(pt, &id) < 0)
		die("lost the stick while identifying it");
	printf("stick: %s%s%s\n", kind_name[id.kind],
	       id.version[0] ? ", " : "", id.version);
	if (bad_xor)
		printf("note: %u frames from the stick failed their XOR check\n",
		       bad_xor);
	return id.kind == DEV_STOCK || id.kind == DEV_MMDVM ? 0 : 1;
}

static int cmd_identify(struct port *pt)
{
	struct ident id;
	if (identify(pt, &id) < 0)
		die("lost the stick while identifying it");
	printf("stick: %s%s%s\n", kind_name[id.kind],
	       id.version[0] ? ", " : "", id.version);
	return id.kind == DEV_UNKNOWN;
}

/* Record what the stick says about itself. The flash cannot be read
 * back through the stock firmware or the bootloader. */
static int cmd_backup(struct port *pt, const char *out)
{
	static const unsigned ask[2] = { CMD_STATUS, CMD_AUTH };
	struct ident id;
	struct frame fr;
	FILE *f;
	time_t t = time(NULL);
	unsigned i;

	if (identify(pt, &id) < 0)
		die("lost the stick while identifying it");
	if (id.kind == DEV_BOOTLOADER)
		die("the stick is in its bootloader: no firmware to record. "
		    "Flash an image to recover");
	if (id.kind == DEV_UNKNOWN)
		die("the stick did not identify itself");
	if ((f = os_fopen_new(out)) == NULL)
		die("cannot create %s: %s", out, errno == EEXIST ?
		    "it already exists" : strerror(errno));

	fprintf(f, "# dv4flash %s backup record, %s", TOOL_VERSION, ctime(&t));
	fprintf(f, "device: %s\nkind: %s\nversion: %s\n", pt->path,
		kind_name[id.kind], id.version);

	if (id.kind == DEV_STOCK) {
		for (i = 0; i < 2; i++) {
			uint8_t rnd[4] = { 0, 0, 0, 0 };
			double end;
			int j;
			pt->rxn = 0;
			if (ask[i] == CMD_AUTH)
				for (j = 0; j < 4; j++)
					rnd[j] = (uint8_t)rand();
			if (send_stock(pt, ask[i], rnd, ask[i] == CMD_AUTH ? 4 : 0) < 0)
				die("write to the stick failed");
			fprintf(f, "\n# replies to command %u%s\n", ask[i],
				ask[i] == CMD_AUTH ? " (4 random bytes sent)" : "");
			end = now_s() + 1.0;
			while (now_s() < end) {
				int r = recv_stock(pt, &fr,
					(int)((end - now_s()) * 1000.0) + 1);
				if (r <= 0)
					break;
				fprintf(f, "frame cmd %u len %zu\n", fr.cmd, fr.len);
				hexdump(f, "  ", fr.pl, fr.len);
			}
		}
		fprintf(f, "\n# The stock flash cannot be read back. To restore, "
			"flash the matching vendor image\n# (V01.77 = "
			"DV4mini_177.fw2).\n");
	}
	fclose(f);
	printf("stick: %s%s%s\nrecord written to %s\n", kind_name[id.kind],
	       id.version[0] ? ", " : "", id.version, out);
	return 0;
}

static void usage(void)
{
	fprintf(stderr,
		"dv4flash %s - DV4mini identify / backup / flash\n"
		"Copyright (C) 2026 MW0MWZ. GPL-2.0: no warranty.\n\n"
		"usage: dv4flash [-d device] [-v] [-y] command\n"
		"  identify          say what is on the stick\n"
		"  backup FILE       record version, status and ID replies\n"
		"  flash IMAGE       flash a .fw2 image (max %u bytes);\n"
		"                    restore = flash the vendor image\n"
		"  -d device         default: the first DV4mini found\n"
		"  -y                do not ask for confirmation\n"
		"  -v                show every frame\n"
		"Stop MMDVMHost and anything else using the stick first.\n",
		TOOL_VERSION, APP_MAX);
	exit(2);
}

int main(int argc, char **argv)
{
	const char *dev = NULL;
	char found[64];
	int assume_yes = 0, opt, rc;
	struct port pt;

	while ((opt = getopt(argc, argv, "d:vyh")) != -1) {
		switch (opt) {
		case 'd': dev = optarg; break;
		case 'v': verbose = 1; break;
		case 'y': assume_yes = 1; break;
		default: usage();
		}
	}
	if (optind >= argc)
		usage();
	if (!dev) {
		if (!os_default_device(found, sizeof(found)))
			die("no DV4mini found: plug it in, or name the port with -d");
		dev = found;
	}
	if (strlen(dev) >= sizeof(pt.path))
		die("device path too long");

	/* Self-check of the page CRC against the published check value. */
	if (crc16_x25((const uint8_t *)"123456789", 9) != 0x906E)
		die("internal CRC self-test failed");

	t_start = now_s();
	os_init();

	pt.s = NULL;
	if (port_open(&pt, dev) < 0)
		die("cannot open %s: %s", dev, os_error());

	if (strcmp(argv[optind], "identify") == 0 && optind + 1 == argc)
		rc = cmd_identify(&pt);
	else if (strcmp(argv[optind], "backup") == 0 && optind + 2 == argc)
		rc = cmd_backup(&pt, argv[optind + 1]);
	else if (strcmp(argv[optind], "flash") == 0 && optind + 2 == argc)
		rc = cmd_flash(&pt, dev, argv[optind + 1], assume_yes);
	else
		usage();

	port_close(&pt);
	return rc;
}
