/*
 * USB CDC-ACM device on the UC3B USBB (full speed), interrupt driven.
 * VID/PID 04d8:000a as the stock firmware, so the vendor tools and the
 * bootloader flow still find the stick.
 *
 * Copyright (C) 2026 MW0MWZ
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef USB_CDC_H
#define USB_CDC_H

#include <stdint.h>

void     usb_init(void);          /* after clocks_init(), irqs still masked */
void     usb_poll(void);          /* main loop: attach on VBUS, refill RX */

int      usb_configured(void);
uint32_t usb_rx_available(void);
int      usb_getc(void);           /* -1 if empty */
/* Never blocks: bytes that do not fit are dropped (and counted), so a
 * host that is not reading can never stall the firmware. */
uint32_t usb_write(const uint8_t *p, uint32_t n);
uint32_t usb_tx_space(void);
uint32_t usb_tx_dropped(void);

#endif
