/*
 * Tiny test payload for the start4 monitor (#170 step 2): loaded with
 * "l C1000000 N C" and run with "g C1000000 N". Blinks the Pi 400 power
 * LED (GPIO 42) N times, 0.2 s on, 0.2 s off, and returns N + 0x100.
 * N is capped at 16, so it returns well inside the 15 s watchdog.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#define REG(a) (*(volatile uint32_t *)(a))
#define GPSET1 REG(0x7e200020)
#define GPCLR1 REG(0x7e20002c)
#define ST_CLO REG(0x7e003004)

static void wait_us(uint32_t us) {
	uint32_t t0 = ST_CLO;
	while (ST_CLO - t0 < us) {
	}
}

__attribute__((section(".text.start")))
uint32_t blink(uint32_t n) {
	if (n > 16)
		n = 16;
	for (uint32_t i = 0; i < n; i++) {
		GPSET1 = 1u << 10;
		wait_us(200000);
		GPCLR1 = 1u << 10;
		wait_us(200000);
	}
	GPSET1 = 1u << 10;   /* leave it on */
	return n + 0x100;
}
