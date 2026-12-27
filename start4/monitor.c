/*
 * start4-mon: serial monitor in a start4.elf test build for the Pi 400
 * (rpi-open-firmware #170). Never in a release: anyone on the serial pins
 * gets full control of the chip.
 *
 * Same protocol as the Pi 3 monitor (bootcode/monitor.c), so the host
 * script bootcode/rbc-load.sh works unchanged (TTY=, LOG= for the Pi 400):
 * all numbers hex, "0x" optional; one reply line per command, "ok" or
 * "err", then the prompt "rbc> ".
 *   r A | w A V | s A M | c A M | d A N | l A N [C] | crc A N
 *   g A [r0..r3]   call VPU code; it must return within 15 s (watchdog)
 *   bsta           the bootloader's state block (tag names and sizes)
 *   otp N          read OTP row N (read only; rows 19-26 refused)
 *   regs           clock and PLL registers
 *   led N          power LED (GPIO 42) on (1) or off (0)
 *   reset          full chip reset through the watchdog
 *   elf A N        check a loaded VPU ELF and list its segments (elf.c)
 *   boot A N [W]   start a loaded VPU ELF like the bootloader does, e.g.
 *                  Broadcom's start4.elf; W = watchdog seconds (default 15)
 *   boot           with no arguments: the same as reset
 * The watchdog stays armed: it is fed while the monitor waits, and after
 * MON_IDLE_S seconds with no input the monitor resets the board, so the
 * lab Pi 400 (no power switch) never hangs.
 *
 * New code, written after bootcode/monitor.c.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include "start4.h"

#define MON_IDLE_S 600u
#define LOAD_IDLE_US (2u * 1000 * 1000)
#define DRAIN_QUIET_US (500u * 1000)

#ifdef HOST
#include "host-mem.h"   /* MEM32/MEM8 on a host buffer, tests only */
#else
#define MEM32(a) (*(volatile uint32_t *)(a))
#define MEM8(a) (*(volatile uint8_t *)(a))
#endif

static char line[128];

void hex8_(uint32_t v) {
	for (int i = 28; i >= 0; i -= 4)
		putc_("0123456789ABCDEF"[(v >> i) & 15]);
}

static void dec(uint32_t v) {
	char b[11];
	int n = 0;
	do {
		b[n++] = (char)('0' + v % 10);
		v /= 10;
	} while (v);
	while (n)
		putc_(b[--n]);
}

uint32_t crc32_buf(uint32_t a, uint32_t n) {
	uint32_t crc = 0xffffffffu;
	for (uint32_t i = 0; i < n; i++) {
		crc ^= MEM8(a + i);
		for (int k = 0; k < 8; k++)
			crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1)));
	}
	return ~crc;
}

static void drain_input(void) {
	while (uart_getc_timeout(DRAIN_QUIET_US) >= 0) {
	}
}

static int hexval(int c) {
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

int parse_hex(const char *s, uint32_t *out) {
	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
		s += 2;
	if (!*s)
		return 0;
	uint32_t v = 0;
	int n = 0;
	for (; *s; s++, n++) {
		int d = hexval(*s);
		if (d < 0 || n >= 8)
			return 0;
		v = (v << 4) | (uint32_t)d;
	}
	*out = v;
	return 1;
}

static int streq(const char *a, const char *b) {
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return *a == *b;
}

int split(char *s, char **argv, int max) {
	int argc = 0;
	while (*s && argc < max) {
		while (*s == ' ')
			*s++ = 0;
		if (!*s)
			break;
		argv[argc++] = s;
		while (*s && *s != ' ')
			s++;
	}
	return argc;
}

/* one line with echo; 0 on the idle timeout */
static int read_line(uint32_t timeout_us) {
	static unsigned n;   /* kept across timeouts: a slow typist loses nothing */
	for (;;) {
		int c = uart_getc_timeout(timeout_us);
		if (c < 0)
			return 0;
		if (c == '\r' || c == '\n') {
			if (n == 0)
				continue;
			putc_('\n');
			line[n] = 0;
			n = 0;
			return 1;
		}
		if ((c == 8 || c == 127) && n > 0) {
			n--;
			puts_("\b \b");
			continue;
		}
		if (c >= ' ' && n < sizeof(line) - 1) {
			line[n++] = (char)c;
			putc_((char)c);
		}
	}
}

static void err(const char *msg, const char *arg) {
	drain_input();
	puts_("err ");
	puts_(msg);
	if (arg) {
		puts_(" ");
		puts_(arg);
	}
	puts_("\n");
}

static void ok_av(uint32_t a, uint32_t v) {
	puts_("ok ");
	hex8_(a);
	puts_(" ");
	hex8_(v);
	puts_("\n");
}

static void cmd_load(uint32_t addr, uint32_t len, int check, uint32_t want) {
	puts_("ok send ");
	dec(len);
	puts_(" bytes as hex\n");
	for (uint32_t i = 0; i < len; i++) {
		int hi = -1, lo = -1;
		while (hi < 0 || lo < 0) {
			int c = uart_getc_timeout(LOAD_IDLE_US);
			if (c < 0) {
				puts_("err timeout after ");
				dec(i);
				puts_(" of ");
				dec(len);
				puts_(" bytes\n");
				return;
			}
			int d = hexval(c);
			if (d < 0)
				continue;
			if (hi < 0)
				hi = d;
			else
				lo = d;
		}
		MEM8(addr + i) = (uint8_t)((hi << 4) | lo);
	}
	uint32_t got = crc32_buf(addr, len);
	if (check && got != want) {
		drain_input();
		puts_("err crc32 ");
		hex8_(got);
		puts_(" want ");
		hex8_(want);
		puts_("\n");
		return;
	}
	puts_("ok crc32 ");
	hex8_(got);
	puts_("\n");
}

static void cmd_dump(uint32_t addr, uint32_t len) {
	for (uint32_t off = 0; off < len; off += 16) {
		hex8_(addr + off);
		putc_(':');
		for (uint32_t i = off; i < off + 16 && i < len; i++) {
			uint8_t b = MEM8(addr + i);
			putc_(' ');
			putc_("0123456789ABCDEF"[b >> 4]);
			putc_("0123456789ABCDEF"[b & 15]);
		}
		putc_('\n');
		wdog_feed();
	}
	puts_("ok\n");
}

#ifndef HOST
typedef uint32_t (*vpu_fn)(uint32_t, uint32_t, uint32_t, uint32_t);
#endif

/* returns 1 when the monitor should end (reset/boot) */
int mon_run(int argc, char **argv) {
	uint32_t a[5] = { 0, 0, 0, 0, 0 };
	const char *c = argv[0];
	int n = argc - 1;

	if (streq(c, "help") || streq(c, "?")) {
		puts_("r A | w A V | s A M | c A M | d A N | l A N [C] | crc A N | g A [r0..r3] | bsta | otp N | regs | led N | reset | elf A N | boot [A N [W]]\nok\n");
		return 0;
	}
	if (n > 5) {
		err("too many arguments", 0);
		return 0;
	}
	for (int i = 1; i < argc; i++) {
		if (!parse_hex(argv[i], &a[i - 1])) {
			err("bad number", argv[i]);
			return 0;
		}
	}
	int word = (c[0] == 'r' || c[0] == 'w' || c[0] == 's' || c[0] == 'c') && c[1] == 0;
	if (word && (a[0] & 3)) {
		err("address not 4-byte aligned", 0);
		return 0;
	}

	if (streq(c, "r") && n == 1) {
		ok_av(a[0], MEM32(a[0]));
	} else if (streq(c, "w") && n == 2) {
		MEM32(a[0]) = a[1];
		puts_("ok\n");
	} else if (streq(c, "s") && n == 2) {
		MEM32(a[0]) |= a[1];
		ok_av(a[0], MEM32(a[0]));
	} else if (streq(c, "c") && n == 2) {
		MEM32(a[0]) &= ~a[1];
		ok_av(a[0], MEM32(a[0]));
	} else if (streq(c, "d") && n == 2) {
		cmd_dump(a[0], a[1]);
	} else if (streq(c, "l") && (n == 2 || n == 3)) {
		cmd_load(a[0], a[1], n == 3, a[2]);
	} else if (streq(c, "crc") && n == 2) {
		puts_("ok crc32 ");
		hex8_(crc32_buf(a[0], a[1]));
		puts_("\n");
	} else if (streq(c, "g") && n >= 1) {
#ifdef HOST
		puts_("ok ret 00000000\n");
#else
		uint32_t r = ((vpu_fn)a[0])(a[1], a[2], a[3], a[4]);
		puts_("ok ret ");
		hex8_(r);
		puts_("\n");
#endif
	} else if (streq(c, "otp") && n == 1) {
		if (a[0] >= 19 && a[0] <= 26) {
			err("rows 19-26 are not read here", 0);
		} else if (a[0] > 66) {
			err("no such row", argv[1]);
		} else {
			uint32_t v;
			if (otp_read(a[0], &v))
				err("otp timeout", 0);
			else
				ok_av(a[0], v);
		}
	} else if (streq(c, "bsta") && n == 0) {
		mon_bsta();
		puts_("ok\n");
	} else if (streq(c, "regs") && n == 0) {
		mon_regs();
		puts_("ok\n");
	} else if (streq(c, "led") && n == 1) {
		mon_led(a[0] != 0);
		puts_("ok\n");
	} else if (streq(c, "elf") && n == 2) {
		cmd_elf(a[0], a[1]);
	} else if (streq(c, "boot") && (n == 2 || n == 3)) {
		cmd_boot(a[0], a[1], n == 3 ? a[2] : 15);
	} else if ((streq(c, "reset") || streq(c, "boot")) && n == 0) {
		puts_("ok reset\n");
		return 1;
	} else {
		err("unknown command or wrong argument count:", c);
	}
	return 0;
}

/* Enter within wait_s opens it at once; with no Enter it opens anyway */
void monitor(uint32_t wait_s) {
	puts_("rbc> monitor: press Enter within ");
	dec(wait_s);
	puts_(" s\n");
	uint32_t t = 0;
	for (;;) {
		int ch = uart_getc_timeout(1000000);
		if (ch == '\r' || ch == '\n')
			break;
		if (ch < 0 && ++t >= wait_s) {
			puts_("rbc> no Enter, monitor open anyway\n");
			break;
		}
	}
	puts_("ok monitor\n");
	for (;;) {
		puts_("rbc> ");
		uint32_t idle = 0;
		int got;
		/* read_line in 10 s slices, so the idle limit counts */
		while (!(got = read_line(10u * 1000000u))) {
			idle += 10;
			if (idle >= MON_IDLE_S) {
				puts_("\nrbc> idle, reset\n");
				return;
			}
		}
		char *argv[6];
		int argc = split(line, argv, 6);
		if (argc && mon_run(argc, argv))
			return;
	}
}
