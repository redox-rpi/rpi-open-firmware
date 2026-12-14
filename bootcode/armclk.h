/*
 * armclk.h: the PLLB settings for an ARM clock and the clock word of the
 * display sampler's records (diag.c), with no hardware access, so the host
 * test (tests/armclk-host.c) checks the same code arm.c and diag.c use.
 *
 * The ARM channel always divides PLLB by 2 and only the VCO moves (#143);
 * above 1750 MHz the VCO uses the x2 feedback prescaler (ANA1 bit 14).
 *
 * Clock word (#150): bits 31:30 the channel divider, bits 29:0 the
 * feedback as NDIV.FRAC (10.20 bits, in units of the 19.2 MHz crystal)
 * with the prescaler applied, so VCO = word[29:0] / 2^20 * 19.2 MHz and
 * ARM = VCO / divider. Without the prescaler this is the old layout
 * (29:20 NDIV, 19:0 FRAC), so readers need no change.
 */
#ifndef ARMCLK_H
#define ARMCLK_H
#include <stdbool.h>
#include <stdint.h>

#define ARMCLK_DIV 2u
#define ARMCLK_MAX_FB_KHZ 1750000u

struct arm_pll {
	uint32_t ndiv, frac, div;
	bool pre;
};

static inline struct arm_pll arm_pll_for(uint32_t mhz) {
	struct arm_pll p;
	p.div = ARMCLK_DIV;
	uint32_t vco_khz = mhz * 1000u * p.div;
	p.pre = vco_khz > ARMCLK_MAX_FB_KHZ;
	uint32_t fb_khz = p.pre ? vco_khz / 2u : vco_khz;
	p.ndiv = fb_khz / 19200u;
	p.frac = (fb_khz % 19200u) * 4096u / 75u; /* rem * 2^20 / 19200 */
	return p;
}

static inline uint32_t arm_clock_word(uint32_t div, uint32_t ndiv, uint32_t frac, bool pre) {
	uint32_t fb = (ndiv & 0x3ffu) << 20 | (frac & 0xfffffu);
	return (div & 3u) << 30 | ((pre ? fb << 1 : fb) & 0x3fffffffu);
}

/* the ARM clock in kHz from a clock word, as a reader decodes it */
static inline uint32_t arm_clock_word_khz(uint32_t w) {
	uint32_t div = w >> 30;
	uint32_t vco = 19200u * (w >> 20 & 0x3ffu) + (((w & 0xfffffu) >> 4) * 19200u >> 16);
	return div ? vco / div : 0;
}
#endif
