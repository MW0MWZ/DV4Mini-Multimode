/*
 * dv4flash OS layer for Linux and other POSIX systems.
 *
 * Copyright (C) 2026 MW0MWZ
 * SPDX-License-Identifier: GPL-2.0-only
 */
#define _DEFAULT_SOURCE

#include "os.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

volatile int os_interrupted;

struct os_serial {
	int fd;
};

static void on_signal(int sig)
{
	(void)sig;
	os_interrupted = 1;
}

void os_init(void)
{
	struct sigaction sa;

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_signal;
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	signal(SIGPIPE, SIG_IGN);
	srand((unsigned)time(NULL) ^ (unsigned)getpid());
}

double os_now(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

void os_sleep_ms(unsigned ms)
{
	struct timespec ts = { ms / 1000u, (long)(ms % 1000u) * 1000000L };
	while (nanosleep(&ts, &ts) != 0 && errno == EINTR && !os_interrupted)
		;
}

const char *os_error(void)
{
	return strerror(errno);
}

/* ------------------------------------------------------------ USB lookup */

static int usb_id_matches(const char *ttyname)
{
	char p[256], v[16] = "", d[16] = "";
	FILE *f;

	snprintf(p, sizeof(p), "/sys/class/tty/%s/device/../idVendor", ttyname);
	if ((f = fopen(p, "r")) == NULL)
		return 0;
	if (!fgets(v, sizeof(v), f))
		v[0] = 0;
	fclose(f);
	snprintf(p, sizeof(p), "/sys/class/tty/%s/device/../idProduct", ttyname);
	if ((f = fopen(p, "r")) == NULL)
		return 0;
	if (!fgets(d, sizeof(d), f))
		d[0] = 0;
	fclose(f);
	return strtoul(v, NULL, 16) == DV4_USB_VID &&
	       strtoul(d, NULL, 16) == DV4_USB_PID;
}

int os_is_usb_serial(const char *path)
{
	return strncmp(path, "/dev/ttyACM", 11) == 0;
}

int os_device_present(const char *path)
{
	return access(path, F_OK) == 0;
}

/* Any /dev/ttyACM* with the DV4mini's VID/PID that we can open. */
static int scan_acm(char *out, size_t osz)
{
	DIR *dir;
	struct dirent *de;

	if ((dir = opendir("/sys/class/tty")) == NULL)
		return 0;
	while ((de = readdir(dir)) != NULL) {
		char dev[64];
		int n;
		if (strncmp(de->d_name, "ttyACM", 6) != 0 ||
		    !usb_id_matches(de->d_name))
			continue;
		n = snprintf(dev, sizeof(dev), "/dev/%s", de->d_name);
		if (n < 0 || (size_t)n >= sizeof(dev) || (size_t)n >= osz)
			continue;              /* name too long: not ours */
		if (access(dev, R_OK | W_OK) == 0) {
			memcpy(out, dev, (size_t)n + 1);
			closedir(dir);
			return 1;
		}
	}
	closedir(dir);
	return 0;
}

int os_find_stick(const char *orig, char *out, size_t osz)
{
	const char *base = strrchr(orig, '/') ? strrchr(orig, '/') + 1 : orig;

	if (access(orig, R_OK | W_OK) == 0 &&
	    (!os_is_usb_serial(orig) || usb_id_matches(base))) {
		snprintf(out, osz, "%s", orig);
		return 1;
	}
	return scan_acm(out, osz);
}

int os_default_device(char *out, size_t osz)
{
	if (scan_acm(out, osz))
		return 1;
	snprintf(out, osz, "/dev/ttyACM0");
	return 1;
}

/* ---------------------------------------------------------------- serial */

struct os_serial *os_serial_open(const char *path)
{
	struct termios tio;
	struct os_serial *s;
	int fd = open(path, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);

	if (fd < 0)
		return NULL;
	if (tcgetattr(fd, &tio) == 0) {
		cfmakeraw(&tio);
		cfsetispeed(&tio, B115200);
		cfsetospeed(&tio, B115200);
		tio.c_cflag |= CLOCAL | CREAD;
		tio.c_cc[VMIN] = 0;
		tio.c_cc[VTIME] = 0;
		tcsetattr(fd, TCSANOW, &tio);
		tcflush(fd, TCIOFLUSH);
	}
	if ((s = malloc(sizeof(*s))) == NULL) {
		close(fd);
		return NULL;
	}
	s->fd = fd;
	return s;
}

void os_serial_close(struct os_serial *s)
{
	if (s) {
		close(s->fd);
		free(s);
	}
}

int os_serial_write(struct os_serial *s, const uint8_t *p, size_t n,
		    int timeout_ms)
{
	double end = os_now() + timeout_ms / 1000.0;

	while (n > 0) {
		ssize_t w = write(s->fd, p, n);
		if (w > 0) {
			p += w;
			n -= (size_t)w;
			continue;
		}
		if (w < 0 && errno != EAGAIN && errno != EINTR)
			return -2;
		if (os_now() > end || os_interrupted)
			return -1;
		struct pollfd pfd = { s->fd, POLLOUT, 0 };
		poll(&pfd, 1, 50);
	}
	return 0;
}

int os_serial_read(struct os_serial *s, uint8_t *p, size_t n, int timeout_ms)
{
	struct pollfd pfd = { s->fd, POLLIN, 0 };
	ssize_t r;
	int pr;

	pr = poll(&pfd, 1, timeout_ms);
	if (pr < 0)
		return errno == EINTR ? 0 : -1;
	if (pr == 0)
		return 0;
	if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))
		return -1;
	r = read(s->fd, p, n);
	if (r > 0)
		return (int)r;
	if (r == 0 || (errno != EAGAIN && errno != EINTR))
		return -1;
	return 0;
}

FILE *os_fopen_new(const char *path)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
	FILE *f;

	if (fd < 0)
		return NULL;
	if ((f = fdopen(fd, "w")) == NULL)
		close(fd);
	return f;
}
