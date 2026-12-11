/*
 * mmdvmprobe: drive an MMDVM modem like MMDVMHost does, receive only.
 *
 * Sends GET_VERSION, SET_CONFIG, SET_FREQ and SET_MODE, then polls
 * GET_STATUS every 250 ms (the host lease) and the DV4Mini-Multimode
 * diagnostics command (0xF1) every 2 s, printing every frame received.
 * It never sends a data command, so the modem has nothing to transmit.
 *
 *   mmdvmprobe [-d dev] [-f hz] [-m mode] [-t seconds] [-i] [-I] [-l]
 *     mode: 1 D-Star 2 DMR 3 YSF 4 P25 5 NXDN 7 M17 (default 3)
 *     -i RXInvert, -I TXInvert, -l YSF low deviation
 *     -x N  transmit N test frames (zero payload) at the mode's frame
 *           rate, at RF level 0 (lowest PA level); D-Star adds a header
 *           before and an EOT after
 *
 * Copyright (C) 2026 MW0MWZ
 * SPDX-License-Identifier: GPL-2.0-only
 */
#define _DEFAULT_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static int fd;
static double t0;

static double now_s(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void send_frame(uint8_t cmd, const uint8_t *p, uint8_t n)
{
	uint8_t f[260];
	f[0] = 0xE0;
	f[1] = (uint8_t)(n + 3);
	f[2] = cmd;
	if (n)
		memcpy(f + 3, p, n);
	if (write(fd, f, n + 3u) != (ssize_t)(n + 3u)) {
		perror("write");
		exit(1);
	}
}

static const char *name(uint8_t c)
{
	switch (c) {
	case 0x00: return "VERSION";
	case 0x01: return "STATUS";
	case 0x70: return "ACK";
	case 0x7F: return "NAK";
	case 0x10: return "DSTAR_HEADER";
	case 0x11: return "DSTAR_DATA";
	case 0x12: return "DSTAR_LOST";
	case 0x13: return "DSTAR_EOT";
	case 0x18: return "DMR_DATA1";
	case 0x19: return "DMR_LOST1";
	case 0x1A: return "DMR_DATA2";
	case 0x1B: return "DMR_LOST2";
	case 0x20: return "YSF_DATA";
	case 0x21: return "YSF_LOST";
	case 0x30: return "P25_HDR";
	case 0x31: return "P25_LDU";
	case 0x32: return "P25_LOST";
	case 0x40: return "NXDN_DATA";
	case 0x41: return "NXDN_LOST";
	case 0x45: return "M17_LINK_SETUP";
	case 0x46: return "M17_STREAM";
	case 0x47: return "M17_PACKET";
	case 0x48: return "M17_LOST";
	case 0x49: return "M17_EOT";
	case 0xF1: return "DIAG";
	case 0xF2: return "TIMING";
	default: return "?";
	}
}

static uint8_t last_status[16];
static int status_shown;
static int rawdump;            /* -r: whole frames in hex */

static void frame(const uint8_t *f, unsigned n)
{
	unsigned i;
	uint8_t c = f[2];

	if (c == 0x01 && n <= sizeof(last_status) + 3) {
		/* Print a status only when it changes. */
		if (status_shown && !memcmp(last_status, f + 3, n - 3))
			return;
		memcpy(last_status, f + 3, n - 3);
		status_shown = 1;
	}
	printf("%8.3f < %-14s", now_s() - t0, name(c));
	if (c == 0x00 || c == 0xF1 || c == 0xF2) {
		printf(" ");
		for (i = c == 0x00 ? 4 : 3; i < n; i++)
			putchar(f[i] >= 0x20 && f[i] < 0x7F ? f[i] : '.');
	} else {
		for (i = 3; i < n && (rawdump || i < 3 + 24); i++)
			printf(" %02x", f[i]);
		if (!rawdump && n > 3 + 24)
			printf(" ... (%u bytes)", n - 3);
	}
	printf("\n");
	fflush(stdout);
}

static uint8_t rb[1024];
static unsigned rn;

static void pump(int ms)
{
	struct pollfd p = { fd, POLLIN, 0 };
	if (poll(&p, 1, ms) > 0) {
		ssize_t r = read(fd, rb + rn, sizeof(rb) - rn);
		if (r <= 0) {
			fprintf(stderr, "read: %s\n", r ? strerror(errno) : "EOF");
			exit(1);
		}
		rn += (unsigned)r;
	}
	for (;;) {
		unsigned i = 0;
		while (i < rn && rb[i] != 0xE0)
			i++;
		if (i) {
			memmove(rb, rb + i, rn - i);
			rn -= i;
		}
		if (rn < 3 || rb[1] < 3) {
			if (rn >= 2 && rb[1] < 3) {
				memmove(rb, rb + 1, --rn);
				continue;
			}
			return;
		}
		if (rn < rb[1])
			return;
		frame(rb, rb[1]);
		i = rb[1];
		memmove(rb, rb + i, rn - i);
		rn -= i;
	}
}

static void le32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

int main(int argc, char **argv)
{
	const char *dev = "/dev/ttyACM0";
	uint32_t hz = 432000000u;
	int mode = 3, secs = 30, rxinv = 0, txinv = 0, lowysf = 0, o;
	int txframes = 0, sent = 0;
	double next_tx = 0;
	struct termios tio;
	uint8_t cfg[22], fq[14];
	double next_status, next_diag, end;

	while ((o = getopt(argc, argv, "d:f:m:t:iIlx:r")) != -1) {
		switch (o) {
		case 'd': dev = optarg; break;
		case 'f': hz = (uint32_t)strtoul(optarg, NULL, 0); break;
		case 'm': mode = atoi(optarg); break;
		case 't': secs = atoi(optarg); break;
		case 'i': rxinv = 1; break;
		case 'I': txinv = 1; break;
		case 'l': lowysf = 1; break;
		case 'x': txframes = atoi(optarg); break;
		case 'r': rawdump = 1; break;
		default:
			fprintf(stderr, "usage: %s [-d dev] [-f hz] [-m mode] "
				"[-t s] [-i] [-I] [-l] [-x n] [-r]\n", argv[0]);
			return 2;
		}
	}
	if (mode < 1 || mode > 7 || mode == 6) {
		fprintf(stderr, "mode must be 1-5 or 7\n");
		return 2;
	}
	fd = open(dev, O_RDWR | O_NOCTTY);
	if (fd < 0) {
		perror(dev);
		return 1;
	}
	tcgetattr(fd, &tio);
	cfmakeraw(&tio);
	cfsetspeed(&tio, B115200);
	tio.c_cc[VMIN] = 0;
	tio.c_cc[VTIME] = 0;
	tcsetattr(fd, TCSANOW, &tio);
	tcflush(fd, TCIOFLUSH);
	t0 = now_s();

	printf("    time   frame\n");
	send_frame(0x00, NULL, 0);
	pump(300);

	/* SET_CONFIG, MMDVMHost layout: flags (bit 7 simplex, bit 0 RX
	 * invert, bit 1 TX invert, bit 3 YSF low deviation), enabled modes,
	 * TX delay /10 ms, mode, RX level, CW level, DMR colour code, DMR
	 * delay, oscillator offset, then the per-mode TX levels. */
	memset(cfg, 128, sizeof(cfg));
	cfg[0] = (uint8_t)(0x80 | (rxinv ? 1 : 0) | (txinv ? 2 : 0) |
			   (lowysf ? 8 : 0));
	cfg[1] = (uint8_t)(mode == 7 ? 0x40 : 1 << (mode - 1));
	cfg[2] = 10;
	cfg[3] = (uint8_t)mode;
	cfg[6] = 1;
	cfg[7] = 0;
	cfg[8] = 128;
	send_frame(0x02, cfg, sizeof(cfg));
	pump(300);

	/* SET_FREQ: 0, RX Hz, TX Hz (LE32), RF level, POCSAG Hz. */
	fq[0] = 0;
	le32(fq + 1, hz);
	le32(fq + 5, hz);
	fq[9] = 0;                     /* RF level 0: no transmit power */
	le32(fq + 10, hz);
	send_frame(0x04, fq, sizeof(fq));
	pump(300);

	send_frame(0x03, (const uint8_t *)&cfg[3], 1);
	pump(300);

	end = now_s() + secs;
	next_status = next_diag = now_s();
	next_tx = now_s() + 1.0;
	while (now_s() < end) {
		if (sent < txframes && now_s() >= next_tx) {
			/* cmd, length (incl. control byte), period (s) */
			static const struct { uint8_t cmd, len; double per; } tf[8] = {
				{ 0, 0, 0 },
				{ 0x11, 12, 0.020 },   /* D-Star data */
				{ 0x1A, 34, 0.060 },   /* DMR slot 2 (simplex) */
				{ 0x20, 121, 0.100 },  /* YSF */
				{ 0x31, 217, 0.180 },  /* P25 LDU */
				{ 0x40, 49, 0.080 },   /* NXDN */
				{ 0, 0, 0 },
				{ 0x46, 49, 0.040 },   /* M17 stream */
			};
			uint8_t fr[255];
			memset(fr, 0, sizeof(fr));
			if (mode == 1 && sent == 0)
				send_frame(0x10, fr, 41);      /* D-Star header */
			send_frame(tf[mode].cmd, fr, tf[mode].len);
			sent++;
			next_tx += tf[mode].per;
			if (sent == txframes) {
				if (mode == 1)
					send_frame(0x13, NULL, 0);  /* D-Star EOT */
				printf("%8.3f > sent %d frames\n", now_s() - t0, sent);
			}
		}
		if (now_s() >= next_status) {
			send_frame(0x01, NULL, 0);
			next_status += 0.25;
		}
		if (now_s() >= next_diag) {
			send_frame(0xF1, NULL, 0);
			send_frame(0xF2, NULL, 0);
			next_diag += 2.0;
		}
		pump(20);
	}
	send_frame(0xF1, NULL, 0);
	send_frame(0xF2, NULL, 0);
	pump(300);
	return 0;
}
