/*
 * start4-hello: the first own code on the Pi 400 VPU (rpi-open-firmware
 * issue #168). It replaces start4.elf; the official EEPROM bootloader
 * below it is unchanged. It writes nothing anywhere except its own RAM,
 * the GPIO/UART/clock registers it uses, and the watchdog: armed at entry
 * (15 s), fed for 40 s, then left to reset the board. If anything here
 * hangs, the watchdog still resets the board (the lab Pi 400 has no
 * power switch).
 *
 * Output on the PL011 UART, GPIO 14/15, 115200 8N1:
 *   banner, entry registers r0..r5, the bootloader's state block
 *   (tag names and sizes; version and boot mode decoded; network data is
 *   not printed), a few clock registers, the 1 MHz timer.
 * Power LED (GPIO 42, the Pi 400's only LED) blinks once a second.
 * Then the board resets and the bootloader starts again.
 *
 * Handover format from lk-overlay platform/bcm28xx/start4/start4.c and
 * librerpi docs/start4.txt (both GPLv2+, community notes, not official).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include "start4.h"

#define GPFSEL1   REG(0x7e200004)
#define GPFSEL4   REG(0x7e200010)
#define GPSET1    REG(0x7e200020)
#define GPCLR1    REG(0x7e20002c)
#define ST_CLO    REG(0x7e003004)

#define UART_DR   REG(0x7e201000)
#define UART_FR   REG(0x7e201018)
#define UART_IBRD REG(0x7e201024)
#define UART_FBRD REG(0x7e201028)
#define UART_LCRH REG(0x7e20102c)
#define UART_CR   REG(0x7e201030)
#define UART_ICR  REG(0x7e201044)

#define CM_UARTCTL REG(0x7e1010f0)
#define CM_UARTDIV REG(0x7e1010f4)
#define CM_PASSWD  0x5a000000u

#define PM_RSTC   REG(0x7e10001c)
#define PM_WDOG   REG(0x7e100024)
#define PM_PASSWD 0x5a000000u

#if MONITOR
#define BUILD_ID_STR "start4-mon " BUILD_ID
#elif OTP
#define BUILD_ID_STR "start4-otp " BUILD_ID
#else
#define BUILD_ID_STR "start4-hello " BUILD_ID
#endif

/* Compatibility flags read by the bootloader (docs/start4.txt): bit 0
 * C0 chip, bit 1 Pi 400, 0x10 USB MSD, 0x20 BCM USB MSD, 0x80 network.
 * config.txt boot_load_flags=1 turns the check off anyway. */
__attribute__((section(".firmware_rev"), used))
const uint32_t firmware_rev[4] = { 0x3 | 0x10 | 0x20 | 0x80, 0, 0, 0 };

/* The bootloader finds "BSTA" and writes the state block's address into
 * word 1 (seen: 0x40000, data at 0xc0040000, 0x1b8 bytes). */
__attribute__((section(".bootloader_state"), used))
volatile uint32_t bootloader_state[4] = { 0x41545342, 0, 0, 0 };

/* watchdog: 16 us ticks, at most 0xfffff (about 16.7 s) */
#define WDOG_TICKS(s) ((uint32_t)(s) << 16)

static void wdog_arm(uint32_t ticks);
void wdog_feed(void) { wdog_arm(WDOG_TICKS(15)); }
#if MONITOR
/* before a jump into other code: 0 = off (as Linux stops it), else s seconds */
void wdog_set(uint32_t s) {
	if (s == 0)
		PM_RSTC = PM_PASSWD | 0x102;
	else
		wdog_arm(s >= 16 ? 0xfffff : WDOG_TICKS(s));
}
#endif

static void wdog_arm(uint32_t ticks) {
	PM_WDOG = PM_PASSWD | (ticks & 0xfffff);
	PM_RSTC = PM_PASSWD | (PM_RSTC & ~0x30u) | 0x20;   /* full reset */
}

void delay_us(uint32_t us) {
	uint32_t t0 = ST_CLO;
	while (ST_CLO - t0 < us) {
	}
}

static void uart_init(void) {
	uint32_t f = GPFSEL1;
	f &= ~((7u << 12) | (7u << 15));
	f |= (4u << 12) | (4u << 15);   /* GPIO 14/15: ALT0, TXD0/RXD0 */
	GPFSEL1 = f;
	UART_CR = 0;
	/* UART clock: 54 MHz crystal / 4 = 13.5 MHz.
	 * 13.5 MHz / (16 * 115200) = 7.324 -> IBRD 7, FBRD 21 (0.324 * 64). */
	CM_UARTCTL = CM_PASSWD | 1;             /* source: oscillator, off */
	delay_us(10);
	CM_UARTDIV = CM_PASSWD | (4u << 12);
	CM_UARTCTL = CM_PASSWD | 1 | (1u << 4); /* enable */
	delay_us(10);
	UART_ICR = 0x7ff;
	UART_IBRD = 7;
	UART_FBRD = 21;
	UART_LCRH = 0x70;   /* 8N1, FIFO */
	UART_CR = 0x301;    /* TX, RX, enable */
}

void putc_(char c) {
	if (c == '\n')
		putc_('\r');
	while (UART_FR & 0x20) {
	}
	UART_DR = (uint8_t)c;
}

void puts_(const char *s) {
	while (*s)
		putc_(*s++);
}

void hex(uint32_t v) {
	puts_("0x");
	for (int i = 28; i >= 0; i -= 4)
		putc_("0123456789abcdef"[(v >> i) & 15]);
}

void kv(const char *k, uint32_t v) {
	puts_(k);
	puts_(" ");
	hex(v);
	puts_("\n");
}

/* -1 if no byte within us; feeds the watchdog while waiting */
int uart_getc_timeout(uint32_t us) {
	uint32_t t0 = ST_CLO;
	while (UART_FR & 0x10) {   /* RX FIFO empty */
		if (ST_CLO - t0 >= us)
			return -1;
		wdog_feed();
	}
	return (int)(UART_DR & 0xff);
}

static void tag_name(uint32_t t) {
	for (int i = 0; i < 4; i++) {
		char c = (char)(t >> (8 * i));
		putc_(c >= ' ' && c <= '~' ? c : '.');
	}
}

/* printable text from a buffer, at most n bytes, stop at NUL */
static void text(const volatile uint8_t *p, int n) {
	for (int i = 0; i < n && p[i]; i++)
		putc_(p[i] >= ' ' && p[i] <= '~' ? (char)p[i] : '.');
}

void mon_led(int on);
static void led(int on) {
	if (on)
		GPSET1 = 1u << (42 - 32);
	else
		GPCLR1 = 1u << (42 - 32);
}

void mon_bsta(void) {
	kv("bsta[0]", bootloader_state[0]);
	kv("bsta[1]", bootloader_state[1]);
	kv("bsta[2]", bootloader_state[2]);
	kv("bsta[3]", bootloader_state[3]);
	uint32_t a = bootloader_state[1];
	if (a == 0) {
		puts_("state: none\n");
		return;
	}
	if (a < 0x40000000u)
		a |= 0xc0000000u;   /* uncached alias */
	const volatile uint32_t *s = (const volatile uint32_t *)a;
	const volatile uint32_t *end = s + 0x1b8 / 4 + 64;  /* hard bound */
	for (int n = 0; n < 16 && s < end; n++) {
		uint32_t tag = s[0], size = s[2];
		puts_("tag ");
		tag_name(tag);
		puts_(" w1 ");
		hex(s[1]);
		puts_(" size ");
		hex(size);
		puts_("\n");
		if (tag == 0x52455642u) {          /* BVER */
			const volatile uint8_t *b = (const volatile uint8_t *)&s[3];
			puts_("  version ");
			text(b, 41);
			puts_(" type ");
			text(b + 41, 8);
			puts_(" date ");
			text(b + 49, 16);
			puts_(" ");
			text(b + 65, 12);
			puts_("\n");
		} else if (tag == 0x4d545342u) {   /* BSTM */
			kv("  boot mode (0 SD, 1 net, 2 USB MSD, 3 USB dev, 4 BCM MSD)", s[4]);
		}
		/* BSTN (network: MAC, IP) and the rest: names and sizes only */
		if (size == 0 || size > 0x400)
			break;
		s += size / 4;
	}
}

void mon_led(int on) { led(on); }

void mon_regs(void) {
	/* clock state: CM and PLLC registers (BCM283x offsets;
	 * whether they mean the same on the BCM2711 is part of the test) */
	kv("CM_VPUCTL", REG(0x7e101008));
	kv("CM_VPUDIV", REG(0x7e10100c));
	kv("CM_PLLC", REG(0x7e101108));
	kv("A2W_PLLC_CTRL", REG(0x7e102120));
	kv("A2W_PLLC_FRAC", REG(0x7e102220));
	kv("A2W_PLLC_CORE0", REG(0x7e102620));
	kv("CM_UARTCTL", CM_UARTCTL);
	kv("CM_UARTDIV", CM_UARTDIV);
}

void hello_main(uint32_t r0, uint32_t r1, uint32_t r2, uint32_t r3,
		uint32_t r4, uint32_t r5) {
	uint32_t t_entry = ST_CLO;
#if MONITOR
	entry_regs[0] = r0;
	entry_regs[1] = r1;
	entry_regs[2] = r2;
	entry_regs[3] = r3;
	entry_regs[4] = r4;
	entry_regs[5] = r5;
#endif

	/* LED first: visible even if the UART part fails */
	uint32_t f = GPFSEL4;
	f &= ~(7u << 6);
	f |= 1u << 6;       /* GPIO 42: output */
	GPFSEL4 = f;
	led(1);
	wdog_arm(WDOG_TICKS(15));

	uart_init();
	puts_("\n\n=== " BUILD_ID_STR ": own VPU code running as start4.elf ===\n");
	kv("ST_CLO at entry", t_entry);
	kv("r0", r0);
	kv("r1", r1);
	kv("r2", r2);
	kv("r3", r3);
	kv("r4", r4);
	kv("r5", r5);
	uint32_t ver;
	__asm__ volatile("version %0" : "=r"(ver));
	kv("version (VPU id)", ver);

	mon_bsta();

	mon_regs();

#if OTP
	otp_report();
#endif
#if OTP_KEY
	otp_key_mode();
#endif
#if MONITOR
	led(1);
	monitor(30);
	puts_("reset\n");
	delay_us(2000);
	wdog_arm(10);
	for (;;) {
	}
#endif

	puts_("blinking the power LED for 40 s, then the watchdog resets the board\n");
	uint32_t t0 = ST_CLO;
	int on = 1;
	while (ST_CLO - t0 < 40u * 1000000u) {
		delay_us(500000);
		wdog_arm(WDOG_TICKS(15));
		on = !on;
		led(on);
		if (on)
			putc_('.');
	}
	puts_("\nstopped feeding the watchdog: reset within 15 s\n");
	for (;;) {
	}
}

/* gcc may emit calls to memset for zero-initialised arrays (-ffreestanding
 * still allows that), so provide a small one */
void *memset(void *d, int c, unsigned long n) {
	volatile unsigned char *p = d;
	while (n--)
		*p++ = (unsigned char)c;
	return d;
}
