/*
 * dv4flash - the operating-system layer: time, Ctrl-C, the serial port,
 * finding the stick again after it re-enumerates, exclusive file create.
 * os_posix.c (Linux and other POSIX systems) and os_win32.c implement it.
 *
 * Copyright (C) 2026 MW0MWZ
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef DV4FLASH_OS_H
#define DV4FLASH_OS_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define DV4_USB_VID 0x04D8u
#define DV4_USB_PID 0x000Au

extern volatile int os_interrupted;    /* set by Ctrl-C */

void        os_init(void);             /* Ctrl-C handling, random seed */
double      os_now(void);              /* monotonic seconds */
void        os_sleep_ms(unsigned ms);
const char *os_error(void);            /* text for the last failure */

/* The device the tool uses without -d: the first port with the DV4mini's
 * USB VID/PID, else the platform default. Returns 0 if none is found. */
int  os_default_device(char *out, size_t osz);

/* After a reset: is the old device still there, and where did the stick
 * come back (orig first, then any port with the DV4mini's VID/PID)? */
int  os_device_present(const char *path);
int  os_is_usb_serial(const char *path);
int  os_find_stick(const char *orig, char *out, size_t osz);

struct os_serial;
struct os_serial *os_serial_open(const char *path);     /* 115200 8N1 raw */
void os_serial_close(struct os_serial *s);
/* 0 written, -1 timed out or interrupted, -2 the device has gone. */
int  os_serial_write(struct os_serial *s, const uint8_t *p, size_t n,
		     int timeout_ms);
/* >0 bytes read, 0 nothing within timeout_ms, -1 the device has gone. */
int  os_serial_read(struct os_serial *s, uint8_t *p, size_t n,
		    int timeout_ms);

/* fopen(path, "w") that fails if the file exists (errno EEXIST). */
FILE *os_fopen_new(const char *path);

#endif
