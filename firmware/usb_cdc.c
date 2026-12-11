/*
 * USB CDC-ACM device on the AT32UC3B USBB, written from the datasheet
 * (doc32059L chapter 22, device mode). Full speed, interrupt driven.
 *
 * Endpoints (allocated in ascending order, 22.7.1.6):
 *   EP0  control         64 bytes, 1 bank
 *   EP1  interrupt IN    16 bytes, 1 bank   (CDC notifications, unused)
 *   EP2  bulk IN         64 bytes, 2 banks  (stick -> host)
 *   EP3  bulk OUT        64 bytes, 2 banks  (host -> stick)
 *
 * Copyright (C) 2026 MW0MWZ
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "uc3b.h"
#include "system.h"
#include "usb_cdc.h"

extern char _evba[];
extern char _irq_usb[];

#define EP_CTRL     0
#define EP_NOTIFY   1
#define EP_IN       2
#define EP_OUT      3
#define EP0_SIZE    64u
#define BULK_SIZE   64u
#define UDINT_EPINT(n)  (1u << (12 + (n)))

/* ------------------------------------------------------------ descriptors */

static const uint8_t dev_desc[18] = {
	18, 1,              /* bLength, DEVICE */
	0x00, 0x02,         /* USB 2.0 */
	0x02, 0x00, 0x00,   /* class CDC */
	EP0_SIZE,
	0xD8, 0x04,         /* VID 0x04D8, as the stock firmware */
	0x0A, 0x00,         /* PID 0x000A */
	0x00, 0x01,         /* bcdDevice 1.00 */
	1, 2, 0,            /* strings: manufacturer, product, no serial */
	1                   /* one configuration */
};

#define CFG_TOTAL 67
static const uint8_t cfg_desc[CFG_TOTAL] = {
	9, 2, CFG_TOTAL, 0, 2, 1, 0, 0x80, 50,      /* bus powered, 100 mA */
	/* interface 0: communications, ACM */
	9, 4, 0, 0, 1, 0x02, 0x02, 0x01, 0,
	5, 0x24, 0x00, 0x10, 0x01,                  /* header, CDC 1.10 */
	5, 0x24, 0x01, 0x00, 1,                     /* call management */
	4, 0x24, 0x02, 0x02,                        /* ACM: line coding/state */
	5, 0x24, 0x06, 0, 1,                        /* union: 0 controls 1 */
	7, 5, 0x80 | EP_NOTIFY, 0x03, 16, 0, 16,    /* interrupt IN */
	/* interface 1: data */
	9, 4, 1, 0, 2, 0x0A, 0x00, 0x00, 0,
	7, 5, 0x80 | EP_IN, 0x02, BULK_SIZE, 0, 0,  /* bulk IN */
	7, 5, EP_OUT, 0x02, BULK_SIZE, 0, 0         /* bulk OUT */
};

static const char *const strings[] = {
	0,                      /* 0: language list, built below */
	"DV4Mini-Multimode",
	"DV4mini Virtual Com",  /* as stock: Pi-Star MCP shows this name */
};

/* ------------------------------------------------------------------ rings */

#define RX_SIZE 512u
#define TX_SIZE 1024u

static uint8_t rx_buf[RX_SIZE];
static volatile uint32_t rx_head;      /* written by the ISR */
static volatile uint32_t rx_tail;      /* written by the main loop */
static uint8_t tx_buf[TX_SIZE];
static volatile uint32_t tx_head;      /* main loop */
static volatile uint32_t tx_tail;      /* ISR */
static volatile uint32_t tx_drops;
static volatile uint8_t  tx_zlp;       /* a full packet went out last */

static uint32_t ring_used(uint32_t head, uint32_t tail, uint32_t size)
{
	return head >= tail ? head - tail : head + size - tail;
}

static uint32_t rx_free(void)
{
	return RX_SIZE - 1u - ring_used(rx_head, rx_tail, RX_SIZE);
}

/* ---------------------------------------------------------------- state */

static volatile uint8_t configured;
static uint8_t config_value;
static uint8_t attached;
static uint8_t line_coding[7] = { 0x00, 0xC2, 0x01, 0x00, 0, 0, 8 };

enum { EP0_IDLE, EP0_IN_DATA, EP0_OUT_DATA, EP0_SET_ADDR, EP0_ADDR_WAIT };
static uint8_t  ep0_state;
static uint8_t  ep0_buf[128];
static const uint8_t *ep0_ptr;
static uint32_t ep0_left;
static uint8_t  ep0_zlp;

/* -------------------------------------------------------------- helpers */

static void fifo_write(uint8_t ep, const uint8_t *p, uint32_t n)
{
	volatile uint8_t *f = USB_FIFO8(ep);
	while (n--)
		*f++ = *p++;
}

static void ep0_configure(void)
{
	USB_UERST |= UERST_EPEN(EP_CTRL);
	USB_UECFG(EP_CTRL) = UECFG_EPTYPE_CTRL | UECFG_EPSIZE_64 |
			     UECFG_EPBK_1 | UECFG_ALLOC;
	USB_UECONSET(EP_CTRL) = UECON_RXSTPE;
	USB_UDINTESET = UDINT_EPINT(EP_CTRL);
	ep0_state = EP0_IDLE;
}

static int ep_config(uint8_t ep, uint32_t cfg)
{
	USB_UERST |= UERST_EPEN(ep);
	USB_UECFG(ep) = cfg | UECFG_ALLOC;
	USB_UECONSET(ep) = UECON_RSTDT;
	return (USB_UESTA(ep) & UESTA_CFGOK) != 0;
}

static void eps_unconfigure(void)
{
	uint8_t ep;
	USB_UDINTECLR = UDINT_EPINT(EP_IN) | UDINT_EPINT(EP_OUT);
	/* free in descending order so no memory window slides (22.7.1.6) */
	for (ep = EP_OUT; ep >= EP_NOTIFY; ep--) {
		USB_UERST &= ~UERST_EPEN(ep);
		USB_UECFG(ep) &= ~UECFG_ALLOC;
	}
	configured = 0;
}

static void eps_configure(void)
{
	eps_unconfigure();
	ep_config(EP_NOTIFY, UECFG_EPTYPE_INT | UECFG_EPDIR_IN |
			     UECFG_EPSIZE_16 | UECFG_EPBK_1);
	ep_config(EP_IN, UECFG_EPTYPE_BULK | UECFG_EPDIR_IN |
			 UECFG_EPSIZE_64 | UECFG_EPBK_2);
	ep_config(EP_OUT, UECFG_EPTYPE_BULK | UECFG_EPSIZE_64 | UECFG_EPBK_2);
	tx_zlp = 0;
	USB_UECONSET(EP_OUT) = UECON_RXOUTE;
	USB_UDINTESET = UDINT_EPINT(EP_IN) | UDINT_EPINT(EP_OUT);
	configured = 1;
	if (tx_head != tx_tail)
		USB_UECONSET(EP_IN) = UECON_TXINE;
}

/* --------------------------------------------------------- control (EP0) */

static void ep0_stall(void)
{
	USB_UECONSET(EP_CTRL) = UECON_STALLRQ;   /* cleared by the next SETUP */
	ep0_state = EP0_IDLE;
}

/* Data stage IN: send p[0..len), never more than the host asked for. */
static void ep0_send(const uint8_t *p, uint32_t len, uint32_t wlength)
{
	if (len > wlength)
		len = wlength;
	ep0_ptr = p;
	ep0_left = len;
	ep0_zlp = (len < wlength) && (len % EP0_SIZE == 0);
	ep0_state = EP0_IN_DATA;
	USB_UECONSET(EP_CTRL) = UECON_RXOUTE | UECON_TXINE;
}

/* No data stage: answer the status stage with a zero-length IN packet. */
static void ep0_status_in(void)
{
	ep0_left = 0;
	ep0_zlp = 1;
	if (ep0_state != EP0_SET_ADDR)
		ep0_state = EP0_IDLE;
	USB_UECONSET(EP_CTRL) = UECON_TXINE;
}

static uint32_t string_desc(uint8_t index)
{
	uint32_t n = 2;
	if (index == 0) {
		ep0_buf[2] = 0x09;              /* English (US) */
		ep0_buf[3] = 0x04;
		n = 4;
	} else {
		const char *s = strings[index];
		while (*s && n + 2 <= sizeof(ep0_buf)) {
			ep0_buf[n++] = (uint8_t)*s++;
			ep0_buf[n++] = 0;
		}
	}
	ep0_buf[0] = (uint8_t)n;
	ep0_buf[1] = 3;
	return n;
}

static void ep0_setup(void)
{
	volatile uint8_t *f = USB_FIFO8(EP_CTRL);
	uint8_t s[8];
	uint8_t i, type, req, ep;
	uint16_t wvalue, windex, wlength;

	for (i = 0; i < 8; i++)
		s[i] = f[i];
	USB_UECONCLR(EP_CTRL) = UECON_TXINE | UECON_RXOUTE;
	USB_UESTACLR(EP_CTRL) = UESTA_RXSTPI;
	ep0_state = EP0_IDLE;

	type = s[0];
	req = s[1];
	wvalue = (uint16_t)(s[2] | (s[3] << 8));
	windex = (uint16_t)(s[4] | (s[5] << 8));
	wlength = (uint16_t)(s[6] | (s[7] << 8));
	ep = (uint8_t)(windex & 0x0F);

	switch ((type << 8) | req) {
	case 0x8006: case 0x8106:                           /* GET_DESCRIPTOR */
		switch (wvalue >> 8) {
		case 1:
			ep0_send(dev_desc, sizeof(dev_desc), wlength);
			return;
		case 2:
			ep0_send(cfg_desc, sizeof(cfg_desc), wlength);
			return;
		case 3:
			if ((wvalue & 0xFF) < sizeof(strings) / sizeof(strings[0])) {
				uint32_t n = string_desc((uint8_t)(wvalue & 0xFF));
				ep0_send(ep0_buf, n, wlength);
				return;
			}
			break;
		}
		break;                  /* incl. device qualifier: full speed only */
	case 0x0005:                                        /* SET_ADDRESS */
		USB_UDCON = (USB_UDCON & ~(UDCON_UADD_MASK | UDCON_ADDEN)) |
			    (wvalue & UDCON_UADD_MASK);
		ep0_state = EP0_SET_ADDR;   /* ADDEN after the status IN */
		ep0_status_in();
		return;
	case 0x0009:                                        /* SET_CONFIGURATION */
		if (wvalue > 1)
			break;
		config_value = (uint8_t)wvalue;
		if (wvalue)
			eps_configure();
		else
			eps_unconfigure();
		ep0_status_in();
		return;
	case 0x8008:                                        /* GET_CONFIGURATION */
		ep0_buf[0] = config_value;
		ep0_send(ep0_buf, 1, wlength);
		return;
	case 0x8000: case 0x8100:                           /* GET_STATUS */
		ep0_buf[0] = 0;
		ep0_buf[1] = 0;
		ep0_send(ep0_buf, 2, wlength);
		return;
	case 0x8200:                                        /* GET_STATUS (ep) */
		if (ep > EP_OUT)
			break;
		ep0_buf[0] = (USB_UECON(ep) & UECON_STALLRQ) ? 1 : 0;
		ep0_buf[1] = 0;
		ep0_send(ep0_buf, 2, wlength);
		return;
	case 0x0201:                                        /* CLEAR_FEATURE (ep) */
		if (wvalue != 0 || ep > EP_OUT)
			break;
		if (ep) {
			USB_UECONCLR(ep) = UECON_STALLRQ;
			USB_UECONSET(ep) = UECON_RSTDT;
		}
		ep0_status_in();
		return;
	case 0x0203:                                        /* SET_FEATURE (ep) */
		if (wvalue != 0 || ep == 0 || ep > EP_OUT)
			break;
		USB_UECONSET(ep) = UECON_STALLRQ;
		ep0_status_in();
		return;
	case 0x0001: case 0x0003:          /* device features: remote wake-up */
		ep0_status_in();
		return;
	case 0x810A:                                        /* GET_INTERFACE */
		ep0_buf[0] = 0;
		ep0_send(ep0_buf, 1, wlength);
		return;
	case 0x010B:                                        /* SET_INTERFACE */
		if (wvalue != 0)
			break;
		ep0_status_in();
		return;
	case 0x2120:                                        /* SET_LINE_CODING */
		ep0_state = EP0_OUT_DATA;
		USB_UECONSET(EP_CTRL) = UECON_RXOUTE;
		return;
	case 0xA121:                                        /* GET_LINE_CODING */
		ep0_send(line_coding, sizeof(line_coding), wlength);
		return;
	case 0x2122:                                 /* SET_CONTROL_LINE_STATE */
	case 0x2123:                                        /* SEND_BREAK */
		ep0_status_in();
		return;
	}
	ep0_stall();
}

static void ep0_rxout(void)
{
	if (ep0_state == EP0_OUT_DATA) {
		volatile uint8_t *f = USB_FIFO8(EP_CTRL);
		uint32_t n = UESTA_BYCT(USB_UESTA(EP_CTRL));
		uint32_t i;
		for (i = 0; i < n && i < sizeof(line_coding); i++)
			line_coding[i] = f[i];
		USB_UESTACLR(EP_CTRL) = UESTA_RXOUTI;
		USB_UECONCLR(EP_CTRL) = UECON_RXOUTE;
		ep0_state = EP0_IDLE;
		ep0_status_in();
		return;
	}
	/* Status stage of an IN transfer (or the host ended it early). */
	USB_UESTACLR(EP_CTRL) = UESTA_RXOUTI;
	USB_UECONCLR(EP_CTRL) = UECON_RXOUTE | UECON_TXINE;
	ep0_left = 0;
	ep0_zlp = 0;
	ep0_state = EP0_IDLE;
}

static void ep0_txini(void)
{
	if (ep0_state == EP0_ADDR_WAIT) {      /* status IN sent: use address */
		USB_UDCON |= UDCON_ADDEN;
		USB_UECONCLR(EP_CTRL) = UECON_TXINE;
		ep0_state = EP0_IDLE;
		return;
	}
	if (ep0_left) {
		uint32_t n = ep0_left > EP0_SIZE ? EP0_SIZE : ep0_left;
		fifo_write(EP_CTRL, ep0_ptr, n);
		ep0_ptr += n;
		ep0_left -= n;
		USB_UESTACLR(EP_CTRL) = UESTA_TXINI;
		return;
	}
	if (ep0_zlp) {
		ep0_zlp = 0;
		USB_UESTACLR(EP_CTRL) = UESTA_TXINI;
		if (ep0_state == EP0_SET_ADDR)
			ep0_state = EP0_ADDR_WAIT;
		return;
	}
	USB_UECONCLR(EP_CTRL) = UECON_TXINE;   /* wait for the status OUT */
}

static void ep0_isr(void)
{
	uint32_t sta = USB_UESTA(EP_CTRL);
	if (sta & UESTA_RXSTPI) {
		ep0_setup();
		return;
	}
	if ((sta & UESTA_RXOUTI) && (USB_UECON(EP_CTRL) & UECON_RXOUTE))
		ep0_rxout();
	sta = USB_UESTA(EP_CTRL);
	if ((sta & UESTA_TXINI) && (USB_UECON(EP_CTRL) & UECON_TXINE))
		ep0_txini();
}

/* ------------------------------------------------------------ bulk data */

static void ep_out_isr(void)
{
	uint32_t sta = USB_UESTA(EP_OUT);
	uint32_t n, head;
	volatile uint8_t *f;

	if (!(sta & UESTA_RXOUTI))
		return;
	n = UESTA_BYCT(sta);
	if (rx_free() < n) {
		/* Leave the bank full (the host is NAKed) until the main loop
		 * has made room; usb_poll() enables the interrupt again. */
		USB_UECONCLR(EP_OUT) = UECON_RXOUTE;
		return;
	}
	USB_UESTACLR(EP_OUT) = UESTA_RXOUTI;     /* before FIFOCON (22.8.2.11) */
	f = USB_FIFO8(EP_OUT);
	head = rx_head;
	while (n--) {
		rx_buf[head] = *f++;
		if (++head == RX_SIZE)
			head = 0;
	}
	rx_head = head;
	USB_UECONCLR(EP_OUT) = UECON_FIFOCON;
}

static void ep_in_isr(void)
{
	uint32_t used, n, tail;
	volatile uint8_t *f;

	if (!(USB_UESTA(EP_IN) & UESTA_TXINI))
		return;
	used = ring_used(tx_head, tx_tail, TX_SIZE);
	if (used == 0 && !tx_zlp) {
		USB_UECONCLR(EP_IN) = UECON_TXINE;
		return;
	}
	USB_UESTACLR(EP_IN) = UESTA_TXINI;       /* before FIFOCON */
	n = used > BULK_SIZE ? BULK_SIZE : used;
	f = USB_FIFO8(EP_IN);
	tail = tx_tail;
	while (n--) {
		*f++ = tx_buf[tail];
		if (++tail == TX_SIZE)
			tail = 0;
	}
	tx_tail = tail;
	/* After a full packet the host may still be waiting for the end of
	 * the transfer: follow it with a short or zero-length packet. */
	tx_zlp = (used >= BULK_SIZE);
	USB_UECONCLR(EP_IN) = UECON_FIFOCON;
}

/* ------------------------------------------------------------------ ISR */

void usb_isr(void)
{
	uint32_t udint = USB_UDINT;

	if (udint & UDINT_EORST) {
		USB_UDINTCLR = UDINT_EORST;
		configured = 0;
		config_value = 0;
		tx_zlp = 0;
		ep0_configure();
	}
	if (udint & UDINT_EPINT(EP_CTRL))
		ep0_isr();
	if (udint & UDINT_EPINT(EP_OUT))
		ep_out_isr();
	if (udint & UDINT_EPINT(EP_IN))
		ep_in_isr();
	(void)USB_UDINT;    /* dummy read: the clears reach the INTC (12.5.3) */
}

/* ------------------------------------------------------------------ API */

void usb_init(void)
{
	uint32_t n;

	/* Reset the controller: the bootloader used it. USBE = 0 resets the
	 * USBB and sets DETACH, so the host sees the stick leave. */
	USB_USBCON = USBCON_UIMOD | USBCON_FRZCLK;
	delay_ms(100);

	USB_USBCON = USBCON_UIMOD | USBCON_OTGPADE | USBCON_USBE | USBCON_FRZCLK;
	USB_USBCON = USBCON_UIMOD | USBCON_OTGPADE | USBCON_USBE;
	for (n = 1000000u; n && !(USB_USBSTA & USBSTA_CLKUSABLE); n--)
		;
	USB_UDCON &= ~(1u << 12);                    /* LS = 0: full speed */

	ep0_configure();
	USB_UDINTESET = UDINT_EORST;
	INTC_IPR(IRQ_GROUP_USBB) = INTC_INTLEVEL(0) |
				   (uint32_t)(_irq_usb - _evba);
	attached = 0;
}

void usb_poll(void)
{
	if (!attached && (USB_USBSTA & USBSTA_VBUS)) {
		USB_UDCON &= ~UDCON_DETACH;
		attached = 1;
	}
	/* RX flow control: let the host send again once there is room. */
	if (configured && !(USB_UECON(EP_OUT) & UECON_RXOUTE) &&
	    rx_free() >= BULK_SIZE)
		USB_UECONSET(EP_OUT) = UECON_RXOUTE;
}

int usb_configured(void)
{
	return configured;
}

uint32_t usb_rx_available(void)
{
	return ring_used(rx_head, rx_tail, RX_SIZE);
}

int usb_getc(void)
{
	uint32_t tail = rx_tail;
	int c;
	if (tail == rx_head)
		return -1;
	c = rx_buf[tail];
	if (++tail == RX_SIZE)
		tail = 0;
	rx_tail = tail;
	return c;
}

uint32_t usb_tx_space(void)
{
	return TX_SIZE - 1u - ring_used(tx_head, tx_tail, TX_SIZE);
}

uint32_t usb_write(const uint8_t *p, uint32_t n)
{
	uint32_t head = tx_head, i;
	if (!configured || n > usb_tx_space()) {
		tx_drops += n;
		return 0;
	}
	for (i = 0; i < n; i++) {
		tx_buf[head] = p[i];
		if (++head == TX_SIZE)
			head = 0;
	}
	tx_head = head;
	USB_UECONSET(EP_IN) = UECON_TXINE;   /* after the head moved */
	return n;
}

uint32_t usb_tx_dropped(void)
{
	return tx_drops;
}
