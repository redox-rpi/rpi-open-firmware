/*
 * Host test for armclk.h (#150): the PLLB settings arm_set_mhz() uses and
 * the display sampler's clock word decode back to the clock asked for,
 * with and without the x2 prescaler.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include "../armclk.h"

static int fails;

static void check(uint32_t mhz, bool want_pre) {
	struct arm_pll p = arm_pll_for(mhz);
	uint32_t w = arm_clock_word(p.div, p.ndiv, p.frac, p.pre);
	uint32_t khz = arm_clock_word_khz(w);
	/* the word without the prescaler: what diag.c wrote before #150 */
	uint32_t old = arm_clock_word_khz(arm_clock_word(p.div, p.ndiv, p.frac, false));
	int ok = p.pre == want_pre && khz + 1000u > mhz * 1000u && khz <= mhz * 1000u;
	printf("%s %4u MHz: ndiv %u frac %05X%s div %u, word %08X -> %u kHz (without the prescaler %u kHz)\n",
	       ok ? "ok  " : "FAIL", mhz, p.ndiv, p.frac, p.pre ? " x2" : "", p.div, w, khz, old);
	fails += !ok;
}

int main(void) {
	check(600, false);
	check(875, false);
	check(1000, true);
	check(1200, true);
	check(1400, true);
	/* the boot setting of arm_clock(): ndiv 48, frac EAAA8, div 2, 469 MHz */
	uint32_t khz = arm_clock_word_khz(arm_clock_word(2, 48, 0xeaaa8, false));
	int ok = khz / 1000u == 469u;
	printf("%s boot word -> %u kHz\n", ok ? "ok  " : "FAIL", khz);
	fails += !ok;
	printf(fails ? "FAIL armclk\n" : "all ok\n");
	return fails != 0;
}
