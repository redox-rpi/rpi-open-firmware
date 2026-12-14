/*
 * redox-rpi bootcode: small printf for the UART.
 *
 * Supports %% %c %s %d %i %u %x %X %p, a '0' flag, a field width and an
 * ignored 'l'. New code.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "hw.h"

/*
 * The serial console of a release boot (rof #86). A release build starts
 * quiet: what it prints goes into a small buffer until config.txt is read.
 * With uart_2ndstage=1 there (the key Broadcom's firmware uses for its
 * own boot log) the buffer goes out and the boot is as verbose as before.
 * Without it the buffer is dropped and only error lines go out: lines
 * that start with "err ", and whatever follows con_loud() (a panic, an
 * exception, a failed boot). An error line before config.txt has been
 * read sends the buffer and keeps the console on, so a failed boot shows
 * how it got there. Monitor builds are always verbose.
 */
enum { CON_ON, CON_BUFFER, CON_OFF };
static int g_con = CON_ON;
static bool g_force; /* this line goes out although the console is off */
#if BOOT
static char g_con_buf[3072];
#else
static char g_con_buf[4]; /* monitor builds never buffer */
#endif
static uint32_t g_con_n, g_con_lost;

static void emit(char c) {
	if (g_con == CON_ON || g_force) {
		uart_putc(c);
	} else if (g_con == CON_BUFFER) {
		if (g_con_n < sizeof g_con_buf)
			g_con_buf[g_con_n++] = c;
		else
			g_con_lost++;
	}
}

/*
 * Time stamps (rof #86): in a release build each line of the boot log
 * starts with the ms since power-on, "[  3374 ms] ". The system timer
 * starts at reset, so this is the time since power-on; the format is the
 * one the Redox side can use too. A stamp is taken when the first
 * character of the line is printed, also into the buffer, so a buffered
 * line keeps its own time. Empty lines get none. Monitor builds print
 * without stamps.
 */
#if BOOT
static bool g_bol = true; /* the next character starts a line */

static void stamp(void) {
	char b[16];
	uint32_t ms = timer_us() / 1000u;
	int i = sizeof b;
	b[--i] = ' ';
	b[--i] = ']';
	b[--i] = 's';
	b[--i] = 'm';
	b[--i] = ' ';
	int digits = 0;
	do {
		b[--i] = (char)('0' + ms % 10u);
		ms /= 10u;
		digits++;
	} while (ms);
	for (; digits < 6; digits++)
		b[--i] = ' ';
	b[--i] = '[';
	for (; i < (int)sizeof b; i++)
		emit(b[i]);
}
#endif

static void out(char c) {
#if BOOT
	if (c == '\n') {
		g_bol = true;
	} else if (g_bol && c != '\r') {
		g_bol = false;
		stamp();
	}
#endif
	emit(c);
}

void con_buffer(void) {
	g_con = CON_BUFFER;
	g_con_n = g_con_lost = 0;
}

void con_loud(void) {
	bool buffered = g_con == CON_BUFFER;
	g_con = CON_ON;
	if (!buffered)
		return;
	for (uint32_t i = 0; i < g_con_n; i++)
		uart_putc(g_con_buf[i]);
	if (g_con_lost)
		printf("(%u bytes of the boot log did not fit the buffer)\n", g_con_lost);
}

void con_config(bool verbose) {
	if (g_con != CON_BUFFER)
		return;
	if (verbose) {
		con_loud();
	} else {
		g_con = CON_OFF;
		g_con_n = 0;
	}
}

static int put_str(const char *s, int width, char pad) {
	int len = 0;
	for (const char *p = s; *p; p++)
		len++;
	int n = 0;
	for (; width > len; width--, n++)
		out(pad);
	for (; *s; s++, n++)
		out(*s);
	return n;
}

static int put_num(uint32_t v, unsigned base, bool upper, bool neg, int width, char pad) {
	char buf[12];
	const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
	int i = sizeof(buf) - 1;
	buf[i] = 0;
	do {
		buf[--i] = digits[v % base];
		v /= base;
	} while (v);
	if (neg) {
		if (pad == '0') {
			out('-');
			return 1 + put_str(&buf[i], width - 1, pad);
		}
		buf[--i] = '-';
	}
	return put_str(&buf[i], width, pad);
}

int vprintf(const char *fmt, va_list ap) {
	int n = 0;
	bool was = g_force;
	if (fmt[0] == 'e' && fmt[1] == 'r' && fmt[2] == 'r' && fmt[3] == ' ') {
		if (g_con == CON_BUFFER)
			con_loud();
		else
			g_force = true;
	}
	for (; *fmt; fmt++) {
		if (*fmt != '%') {
			out(*fmt);
			n++;
			continue;
		}
		fmt++;
		char pad = ' ';
		int width = 0;
		if (*fmt == '0') {
			pad = '0';
			fmt++;
		}
		while (*fmt >= '0' && *fmt <= '9')
			width = width * 10 + (*fmt++ - '0');
		if (*fmt == 'l')
			fmt++;
		switch (*fmt) {
		case 'c':
			out((char)va_arg(ap, int));
			n++;
			break;
		case 's': {
			const char *s = va_arg(ap, const char *);
			n += put_str(s ? s : "(null)", width, ' ');
			break;
		}
		case 'd':
		case 'i': {
			int32_t v = va_arg(ap, int32_t);
			n += put_num(v < 0 ? -(uint32_t)v : (uint32_t)v, 10, false, v < 0, width, pad);
			break;
		}
		case 'u':
			n += put_num(va_arg(ap, uint32_t), 10, false, false, width, pad);
			break;
		case 'x':
		case 'X':
			n += put_num(va_arg(ap, uint32_t), 16, *fmt == 'X', false, width, pad);
			break;
		case 'p':
			n += put_str("0x", 0, ' ');
			n += put_num((uint32_t)va_arg(ap, void *), 16, false, false, 8, '0');
			break;
		case '%':
			out('%');
			n++;
			break;
		case 0:
			g_force = was;
			return n;
		default:
			out('%');
			out(*fmt);
			n += 2;
		}
	}
	g_force = was;
	return n;
}

int printf(const char *fmt, ...) {
	va_list ap;
	va_start(ap, fmt);
	int n = vprintf(fmt, ap);
	va_end(ap);
	return n;
}
