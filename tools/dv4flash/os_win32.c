/*
 * dv4flash OS layer for Windows: Win32 comm API, SetupAPI to find the
 * stick's COM port by USB VID/PID.
 *
 * Copyright (C) 2026 MW0MWZ
 * SPDX-License-Identifier: GPL-2.0-only
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <setupapi.h>
#include <initguid.h>              /* define GUID_DEVCLASS_PORTS here */
#include <devguid.h>

#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "os.h"

volatile int os_interrupted;

struct os_serial {
	HANDLE h;
	int timeout_ms;                    /* read timeout last set, -1 none */
};

static DWORD last_error;

static BOOL WINAPI on_ctrl(DWORD type)
{
	if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT ||
	    type == CTRL_CLOSE_EVENT) {
		os_interrupted = 1;
		return TRUE;
	}
	return FALSE;
}

void os_init(void)
{
	SetConsoleCtrlHandler(on_ctrl, TRUE);
	srand((unsigned)time(NULL) ^ (unsigned)_getpid() ^
	      (unsigned)GetTickCount());
}

double os_now(void)
{
	static LARGE_INTEGER freq;
	LARGE_INTEGER c;

	if (!freq.QuadPart)
		QueryPerformanceFrequency(&freq);
	QueryPerformanceCounter(&c);
	return (double)c.QuadPart / (double)freq.QuadPart;
}

void os_sleep_ms(unsigned ms)
{
	Sleep(ms);
}

const char *os_error(void)
{
	static char buf[256];
	DWORD n;

	if (!last_error)
		return strerror(errno);
	n = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM |
			   FORMAT_MESSAGE_IGNORE_INSERTS, NULL, last_error, 0,
			   buf, sizeof(buf), NULL);
	while (n && (buf[n - 1] == '\r' || buf[n - 1] == '\n' ||
		     buf[n - 1] == '.'))
		buf[--n] = 0;
	if (!n)
		snprintf(buf, sizeof(buf), "Windows error %lu",
			 (unsigned long)last_error);
	return buf;
}

/* ------------------------------------------------------------ USB lookup */

/* "COM12" from "COM12", "\\.\COM12" or "com12". */
static const char *com_name(const char *path)
{
	if (strncmp(path, "\\\\.\\", 4) == 0)
		path += 4;
	return path;
}

/* Does this device's hardware ID list contain USB\VID_04D8&PID_000A? */
static int dev_matches(HDEVINFO set, SP_DEVINFO_DATA *dev)
{
	char ids[1024], want[32];
	DWORD type, size = 0;
	const char *p;

	if (!SetupDiGetDeviceRegistryPropertyA(set, dev, SPDRP_HARDWAREID,
					       &type, (BYTE *)ids,
					       sizeof(ids) - 2, &size))
		return 0;
	ids[size < sizeof(ids) - 2 ? size : sizeof(ids) - 2] = 0;
	ids[sizeof(ids) - 1] = 0;
	snprintf(want, sizeof(want), "USB\\VID_%04X&PID_%04X",
		 DV4_USB_VID, DV4_USB_PID);
	for (p = ids; *p; p += strlen(p) + 1)
		if (_strnicmp(p, want, strlen(want)) == 0)
			return 1;
	return 0;
}

/* Each present COM port with the DV4mini's VID/PID, in turn: calls fn with
 * its name ("COM5") until fn returns nonzero. */
static int each_stick_port(int (*fn)(const char *, void *), void *arg)
{
	HDEVINFO set = SetupDiGetClassDevsA(&GUID_DEVCLASS_PORTS, NULL, NULL,
					    DIGCF_PRESENT);
	SP_DEVINFO_DATA dev;
	DWORD i;
	int found = 0;

	if (set == INVALID_HANDLE_VALUE)
		return 0;
	dev.cbSize = sizeof(dev);
	for (i = 0; !found && SetupDiEnumDeviceInfo(set, i, &dev); i++) {
		char name[32];
		DWORD type, size = sizeof(name) - 1;
		HKEY key;

		if (!dev_matches(set, &dev))
			continue;
		key = SetupDiOpenDevRegKey(set, &dev, DICS_FLAG_GLOBAL, 0,
					   DIREG_DEV, KEY_READ);
		if (key == INVALID_HANDLE_VALUE)
			continue;
		memset(name, 0, sizeof(name));
		if (RegQueryValueExA(key, "PortName", NULL, &type,
				     (BYTE *)name, &size) == ERROR_SUCCESS &&
		    type == REG_SZ && strncmp(name, "COM", 3) == 0)
			found = fn(name, arg);
		RegCloseKey(key);
	}
	SetupDiDestroyDeviceInfoList(set);
	return found;
}

struct pick {
	const char *want;                  /* NULL: any */
	char *out;
	size_t osz;
};

static int pick_port(const char *name, void *arg)
{
	struct pick *pk = arg;

	if (pk->want && _stricmp(name, pk->want) != 0)
		return 0;
	snprintf(pk->out, pk->osz, "%s", name);
	return 1;
}

int os_is_usb_serial(const char *path)
{
	(void)path;
	return 1;                          /* every COM port may come and go */
}

int os_device_present(const char *path)
{
	char target[512];
	return QueryDosDeviceA(com_name(path), target, sizeof(target)) != 0;
}

int os_find_stick(const char *orig, char *out, size_t osz)
{
	struct pick pk = { com_name(orig), out, osz };

	if (each_stick_port(pick_port, &pk))
		return 1;
	pk.want = NULL;
	return each_stick_port(pick_port, &pk);
}

int os_default_device(char *out, size_t osz)
{
	struct pick pk = { NULL, out, osz };
	return each_stick_port(pick_port, &pk);
}

/* ---------------------------------------------------------------- serial */

struct os_serial *os_serial_open(const char *path)
{
	char full[64];
	struct os_serial *s;
	HANDLE h;
	DCB dcb;

	snprintf(full, sizeof(full), "\\\\.\\%s", com_name(path));
	h = CreateFileA(full, GENERIC_READ | GENERIC_WRITE, 0, NULL,
			OPEN_EXISTING, 0, NULL);
	if (h == INVALID_HANDLE_VALUE) {
		last_error = GetLastError();
		return NULL;
	}
	memset(&dcb, 0, sizeof(dcb));
	dcb.DCBlength = sizeof(dcb);
	if (GetCommState(h, &dcb)) {
		dcb.BaudRate = CBR_115200;
		dcb.ByteSize = 8;
		dcb.Parity = NOPARITY;
		dcb.StopBits = ONESTOPBIT;
		dcb.fBinary = TRUE;
		dcb.fParity = FALSE;
		dcb.fOutxCtsFlow = FALSE;
		dcb.fOutxDsrFlow = FALSE;
		dcb.fDtrControl = DTR_CONTROL_ENABLE;   /* as Linux on open */
		dcb.fRtsControl = RTS_CONTROL_ENABLE;
		dcb.fDsrSensitivity = FALSE;
		dcb.fOutX = FALSE;
		dcb.fInX = FALSE;
		dcb.fErrorChar = FALSE;
		dcb.fNull = FALSE;
		dcb.fAbortOnError = FALSE;
		SetCommState(h, &dcb);
	}
	SetupComm(h, 4096, 4096);
	PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR | PURGE_RXABORT |
		  PURGE_TXABORT);
	if ((s = malloc(sizeof(*s))) == NULL) {
		CloseHandle(h);
		return NULL;
	}
	s->h = h;
	s->timeout_ms = -1;
	return s;
}

void os_serial_close(struct os_serial *s)
{
	if (s) {
		CloseHandle(s->h);
		free(s);
	}
}

/* Read returns as soon as any byte is there, or after read_ms
 * (COMMTIMEOUTS: interval and multiplier MAXDWORD, constant > 0); 0 means
 * return at once. A write may block for up to 2 s. */
static void set_timeouts(struct os_serial *s, int read_ms)
{
	COMMTIMEOUTS to;

	if (s->timeout_ms == read_ms)
		return;
	memset(&to, 0, sizeof(to));
	to.ReadIntervalTimeout = MAXDWORD;
	if (read_ms > 0) {
		to.ReadTotalTimeoutMultiplier = MAXDWORD;
		to.ReadTotalTimeoutConstant = (DWORD)read_ms;
	}
	to.WriteTotalTimeoutConstant = 2000;
	SetCommTimeouts(s->h, &to);
	s->timeout_ms = read_ms;
}

int os_serial_write(struct os_serial *s, const uint8_t *p, size_t n,
		    int timeout_ms)
{
	double end = os_now() + timeout_ms / 1000.0;

	while (n > 0) {
		DWORD w = 0;
		if (s->timeout_ms < 0)
			set_timeouts(s, 0);
		if (!WriteFile(s->h, p, (DWORD)n, &w, NULL)) {
			last_error = GetLastError();
			return -2;
		}
		p += w;
		n -= w;
		if (n && (os_now() > end || os_interrupted))
			return -1;
	}
	return 0;
}

int os_serial_read(struct os_serial *s, uint8_t *p, size_t n, int timeout_ms)
{
	DWORD r = 0;

	/* Read in slices of at most 100 ms so Ctrl-C is seen promptly. */
	while (1) {
		int slice = timeout_ms > 100 ? 100 : timeout_ms;
		set_timeouts(s, slice);
		if (!ReadFile(s->h, p, (DWORD)n, &r, NULL)) {
			last_error = GetLastError();
			return -1;          /* unplugged or reset */
		}
		if (r > 0)
			return (int)r;
		timeout_ms -= slice;
		if (timeout_ms <= 0 || os_interrupted)
			return 0;
	}
}

FILE *os_fopen_new(const char *path)
{
	int fd = _open(path, _O_WRONLY | _O_CREAT | _O_EXCL | _O_TEXT,
		       _S_IREAD | _S_IWRITE);
	FILE *f;

	if (fd < 0)
		return NULL;
	if ((f = _fdopen(fd, "w")) == NULL)
		_close(fd);
	return f;
}
