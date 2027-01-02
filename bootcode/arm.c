/*
 * redox-rpi bootcode: start the ARM cores (#230 M2 step 2).
 *
 * Maps the SDRAM and the peripherals into the ARM's address space, sets
 * the ARM clock from PLLB, powers the ARM domain and releases the bridge,
 * so the four Cortex-A53 cores start fetching at ARM address 0 (bus
 * 0xc0000000). With aarch64 the cores start in AArch64 at EL3, as an
 * armstub8 expects; the code at ARM 0 must be in SDRAM already.
 *
 * Sequence and values from rpi-open-firmware (Kristina Brooks, GPLv2+),
 * drivers/BCM2708ArmControl.cc (map, ARM_CONTROL0/1, PLLB, bridge with
 * the BRESP table), drivers/BCM2708PowerManagement.cc (power-up of
 * PM_PROC) and drivers/BCM2708ClockDomains.cc (PLLB DIG values),
 * upstream commit of 2019-02-04, rewritten in C. The AArch64 bit
 * (ARM_CONTROL0 bit 9, the Cortex-A53's AA64nAA32 input) is defined
 * there but never set. Register names from Broadcom's headers (BSD).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "hw.h"

#define ARM_MEMORY_BASE 0xc0000000u /* bus address of ARM 0 */
#define ARM_PERIPH_ARM 0x3f000000u  /* peripherals as the ARM sees them */
#define ARM_PERIPH_BUS 0x7e000000u
#define ARM_C0_AARCH64 0x00000200u
#define PM_CFG_CLR 0xfffcffffu

/* bridge response bits, cycled while the ARM is held, as upstream does */
static const uint8_t bresp_tab[] = {
	0x10, 0x14, 0x10, 0x14, 0x10, 0x14, 0x10, 0x14, 0x10, 0x1C, 0x18, 0x1C, 0x18, 0x0,
	0x10, 0x14, 0x10, 0x1C, 0x10, 0x14, 0x10, 0x14, 0x10, 0x14, 0x10, 0x14, 0x10, 0x0,
	0x10, 0x14, 0x10, 0x1C, 0x18, 0x1C, 0x10, 0x14, 0x18, 0x1C, 0x10, 0x14, 0x10, 0x0,
	0x10, 0x14, 0x18, 0x14, 0x10, 0x14, 0x10, 0x14, 0x10, 0x14, 0x10, 0x14, 0x10, 0x0,
	0x10, 0x14, 0x18, 0x14, 0x18, 0x14, 0x10, 0x14, 0x10, 0x14, 0x10, 0x14, 0x18, 0x0,
};

static void osc_ticks(uint32_t n) {
	CM_OSCCOUNT = CM_PASSWORD | n;
	while (CM_OSCCOUNT != 0) {
	}
}

static bool pm_wait(uint32_t bit) {
	for (int i = 0; i < 20; i++) {
		if (PM_PROC & bit)
			return true;
		osc_ticks(2);
	}
	return false;
}

static void pm_write(uint32_t *pmv, uint32_t v) {
	*pmv = v;
	PM_PROC = v;
}

/* power up the ARM domain: POWUP, POWOK (trying CFG 1..3), ISPOW, MEMREP,
 * MRDONE, ISFUNC; returns false with a message on a timeout */
static bool arm_power_on(void) {
	uint32_t pmv;
	pm_write(&pmv, ((PM_PROC & PM_PROC_ARMRSTN_CLR) & PM_CFG_CLR) | PM_PASSWORD);
	udelay(15);
	pm_write(&pmv, pmv | PM_GNRIC_POWUP_SET);
	bool ok = false;
	for (uint32_t cfg = 1; cfg <= 4; cfg++) {
		if (pm_wait(PM_GNRIC_POWOK_SET)) {
			ok = true;
			break;
		}
		if (cfg == 4)
			break;
		pm_write(&pmv, (pmv & PM_CFG_CLR) | (cfg << PM_GNRIC_CFG_LSB));
	}
	if (!ok) {
		printf("err arm: no POWOK, PM_PROC %08X\n", PM_PROC);
		return false;
	}
	pm_write(&pmv, pmv | PM_GNRIC_ISPOW_SET);
	pm_write(&pmv, pmv | PM_GNRIC_MEMREP_SET);
	if (!pm_wait(PM_GNRIC_MRDONE_SET)) {
		printf("err arm: no MRDONE, PM_PROC %08X\n", PM_PROC);
		return false;
	}
	pm_write(&pmv, pmv | PM_GNRIC_ISFUNC_SET);
	return true;
}

static void arm_release_reset(void) {
	PM_PROC |= PM_PASSWORD | PM_PROC_ARMRSTN_SET;
	udelay(300);
}

/* ARM clock: PLLB = 19.2 MHz * (48 + 0xeaaa8 / 2^20), about 939 MHz,
 * ARM channel / 2, so the cores run at about 470 MHz */
static bool g_pllb_up;    /* arm_clock() ran */
static bool g_arm_quiet;  /* arm_set_mhz: only failures on the serial line (armsw) */
static uint32_t g_lock_us; /* the last relock time, 0 when it did not lock */
static bool g_lock_changed;

static uint32_t pllb_lock_wait(bool changed);

static void arm_clock(void) {
	g_pllb_up = true;
	A2W_XOSC_CTRL |= A2W_PASSWORD | A2W_XOSC_CTRL_PLLBEN_SET;
	A2W_PLLB_FRAC = A2W_PASSWORD | 0xeaaa8;
	A2W_PLLB_CTRL = A2W_PASSWORD | 48 | 0x1000;
	CM_PLLB = CM_PASSWORD | CM_PLLB_DIGRST_SET | CM_PLLB_ANARST_SET;
	CM_PLLB = CM_PASSWORD | CM_PLLB_DIGRST_SET | CM_PLLB_ANARST_SET | CM_PLLB_HOLDARM_SET;
	A2W_PLLB_ANA3 = A2W_PASSWORD | 0x100;
	A2W_PLLB_ANA2 = A2W_PASSWORD | 0x0;
	A2W_PLLB_ANA1 = A2W_PASSWORD | 0x140000;
	A2W_PLLB_ANA0 = A2W_PASSWORD | 0x0;

	/* DIG values: write them back with some bits cleared, start the
	 * PLL, then write them again with the bits set (upstream setDigValues) */
	uint32_t d0 = A2W_PLLB_DIG0, d1 = A2W_PLLB_DIG1, d2 = A2W_PLLB_DIG2, d3 = A2W_PLLB_DIG3;
	CM_PLLB = CM_PASSWORD | 0xaa;
	A2W_PLLB_DIG3 = A2W_PASSWORD | d3;
	A2W_PLLB_DIG2 = A2W_PASSWORD | (d2 & 0xffeffbfe);
	A2W_PLLB_DIG1 = A2W_PASSWORD | (d1 & ~(1u << 14));
	A2W_PLLB_DIG0 = A2W_PASSWORD | d0;
	A2W_PLLB_CTRL = A2W_PASSWORD | 0x20000 | A2W_PLLB_CTRL;
	A2W_PLLB_DIG3 = A2W_PASSWORD | (d3 | 0x42);
	A2W_PLLB_DIG2 = A2W_PASSWORD | d2;
	A2W_PLLB_DIG1 = A2W_PASSWORD | d1;
	A2W_PLLB_DIG0 = A2W_PASSWORD | d0;

	A2W_PLLB_ARM = A2W_PASSWORD | 2;
	CM_PLLB = CM_PASSWORD | CM_PLLB_DIGRST_SET | CM_PLLB_ANARST_SET | CM_PLLB_HOLDARM_SET | CM_PLLB_LOADARM_SET;
	CM_PLLB = CM_PASSWORD | CM_PLLB_DIGRST_SET | CM_PLLB_ANARST_SET | CM_PLLB_HOLDARM_SET;
	CM_PLLB = CM_PASSWORD | CM_PLLB_HOLDARM_SET;
	/*
	 * The channel stays held until PLLB has locked (#127), up to 10 ms and
	 * one more 10 ms; then it is released anyway, with an error line.
	 */
	uint32_t us = pllb_lock_wait(true);
	if (!us)
		us = pllb_lock_wait(false);
	CM_PLLB = CM_PASSWORD;
	CM_ARMCTL = CM_PASSWORD | 4 | CM_ARMCTL_ENAB_SET; /* source 4 = PLLB ARM */
	if (us)
		printf("arm: PLLB locked in %u us\n", us);
	else
		printf("err arm: PLLB not locked after 20 ms (CM_LOCK %08X), ARM channel released anyway\n", CM_LOCK);
}

/*
 * ARM clock changes for the mailbox (rpi-firmwared's governor, tag
 * 0x00038002). The ARM channel always divides PLLB by 2, and only the
 * PLLB VCO moves: 1200 MHz for 600 MHz, 2000 MHz for 1000 MHz, 2400 MHz
 * for 1200 MHz (#143). Switching the channel divider between /2 and /1
 * while Redox ran crashed it on the 3B+ (Pi test 811) and on the Zero
 * 2 W (#139); the reference firmware keeps the divider at /2 and moves
 * the VCO (our register dump, Pi test 778).
 *
 * Above 1750 MHz the VCO needs the x2 feedback prescaler (ANA1 bit 14),
 * as Linux's clk-bcm2835 does it. The four ANA registers reach the PLL as
 * one transfer when ANA0 is written, so they are always written ANA3 to
 * ANA0; Pi test row 404 wrote ANA1 alone, and PLLB never locked. When
 * the prescaler goes on, NDIV/FRAC change first and the ANA registers
 * after; when it goes off, the ANA registers first. So the VCO never runs
 * above the old or the new rate on the way.
 *
 * The channel is held while PLLB relocks, so the cores just stop for a
 * moment (the generic timer runs from the crystal). If PLLB does not
 * lock, the old setting goes back before the hold is released. A request
 * for the rate in use changes nothing and does not hold the channel. The top rate is
 * capped (arm_max_mhz, monitor "armmax").
 *
 * On a 3B+ whose PMIC answers (arm_core_dvs, boot64.c), the core voltage
 * goes up to start.elf's 1.4 GHz value before the clock goes above
 * 1000 MHz, and back to the power-on 1.2 V after it came down (#72). If
 * the PMIC write fails, the clock goes to 1000 MHz at most.
 */
#define ARM_MIN_MHZ 600u
#define ARM_NOM_MHZ 1000u
#define CORE_NOM 0xC0u  /* 1.200 V, the PMIC after power-on */
#define CORE_HIGH 0xD9u /* 1.35625 V, start.elf at 1.4 GHz (Pi test row 409) */
bool arm_core_dvs;
static uint32_t g_core = CORE_NOM;
uint32_t arm_max_mhz = 1200;
/*
 * The clock the ARM starts at (rof #44): boot64 sets it to the top rate,
 * so the kernel and the services before rpi-firmwared run at full speed
 * instead of arm_clock()'s 469 MHz, and the governor's first raise, a
 * clock change while Redox runs (#139), has nothing left to do. 0 keeps
 * 469 MHz (the monitor's arm command).
 */
uint32_t arm_start_mhz;
static uint32_t g_arm_ndiv = 48, g_arm_frac = 0xeaaa8, g_arm_div = 2;
static bool g_arm_pre;

#define ARM_DIV 2u
#define PLLB_ANA1 0x140000u    /* arm_clock()'s value */
#define PLLB_ANA1_PRE 0x4000u  /* x2 feedback prescaler */
#define PLLB_MAX_FB_KHZ 1750000u

uint32_t arm_khz(void) {
	uint32_t fb = 19200u * g_arm_ndiv + (((g_arm_frac >> 4) * 19200u) >> 16);
	return fb * (g_arm_pre ? 2u : 1u) / g_arm_div;
}

/* what PLLB is programmed to (arm_clock), apart from the rate in use */
static uint32_t g_pll_ndiv = 48, g_pll_frac = 0xeaaa8;
static bool g_pll_pre;

/* ANA3 to ANA0: the PLL takes all four when ANA0 is written */
static void pllb_ana(bool pre) {
	A2W_PLLB_ANA3 = A2W_PASSWORD | 0x100;
	A2W_PLLB_ANA2 = A2W_PASSWORD | 0x0;
	A2W_PLLB_ANA1 = A2W_PASSWORD | PLLB_ANA1 | (pre ? PLLB_ANA1_PRE : 0);
	A2W_PLLB_ANA0 = A2W_PASSWORD | 0x0;
}

/*
 * Wait for PLLB's lock (rof #127). CM_LOCK has a raw lock bit (LOCKB) and a
 * filtered one (FLOCKB). Test 723: after a new NDIV, FLOCKB stayed set
 * while LOCKB dropped, so waiting for FLOCKB released the ARM channel on
 * an unlocked PLL, and Redox hung. So after a change: wait up to 20 us for
 * LOCKB to drop, then until LOCKB has been set for 20 us without a break
 * (and FLOCKB too). Returns the time in us, or 0 when PLLB did not lock
 * within 10 ms.
 */
static uint32_t pllb_lock_wait(bool changed) {
	uint32_t t0 = timer_us();
	if (changed)
		while ((CM_LOCK & CM_LOCK_LOCKB_SET) && timer_us() - t0 < 20u)
			;
	uint32_t since = 0;
	bool held = false;
	for (;;) {
		uint32_t now = timer_us();
		if ((CM_LOCK & (CM_LOCK_LOCKB_SET | CM_LOCK_FLOCKB_SET)) ==
		    (CM_LOCK_LOCKB_SET | CM_LOCK_FLOCKB_SET)) {
			if (!held) {
				held = true;
				since = now;
			} else if (now - since >= 20u) {
				return now - t0;
			}
		} else {
			held = false;
		}
		if (now - t0 > 10000u)
			return 0;
	}
}

/*
 * PLLB to ndiv/frac with or without the prescaler, and the ARM channel to
 * div; the channel must be held. True when PLLB was written.
 */
static bool pllb_set(uint32_t ndiv, uint32_t frac, bool pre, uint32_t div) {
	bool changed = ndiv != g_pll_ndiv || frac != g_pll_frac || pre != g_pll_pre;
	if (changed) {
		bool ana_first = g_pll_pre && !pre;
		if (ana_first && pre != g_pll_pre)
			pllb_ana(pre);
		A2W_PLLB_FRAC = A2W_PASSWORD | frac;
		A2W_PLLB_CTRL = A2W_PASSWORD | 0x20000 | 0x1000 | ndiv;
		if (!ana_first && pre != g_pll_pre)
			pllb_ana(pre);
		g_pll_ndiv = ndiv;
		g_pll_frac = frac;
		g_pll_pre = pre;
	}
	if (div != g_arm_div) {
		A2W_PLLB_ARM = A2W_PASSWORD | div;
		CM_PLLB = CM_PASSWORD | CM_PLLB_HOLDARM_SET | CM_PLLB_LOADARM_SET;
		CM_PLLB = CM_PASSWORD | CM_PLLB_HOLDARM_SET;
	}
	return changed;
}

uint32_t arm_set_mhz(uint32_t mhz) {
	if (mhz < ARM_MIN_MHZ)
		mhz = ARM_MIN_MHZ;
	if (mhz > arm_max_mhz)
		mhz = arm_max_mhz;
	if (arm_core_dvs && mhz > ARM_NOM_MHZ && g_core != CORE_HIGH) {
		if (pmic_core_set(CORE_HIGH)) {
			g_core = CORE_HIGH;
			if (!g_arm_quiet)
				printf("arm: core 1356 mV\n");
		} else {
			mhz = ARM_NOM_MHZ;
		}
	}
	uint32_t div = ARM_DIV;
	uint32_t vco_khz = mhz * 1000u * div;
	bool pre = vco_khz > PLLB_MAX_FB_KHZ;
	uint32_t fb_khz = pre ? vco_khz / 2u : vco_khz;
	uint32_t ndiv = fb_khz / 19200u, rem = fb_khz % 19200u;
	uint32_t frac = rem * 4096u / 75u; /* rem * 2^20 / 19200 */
	uint32_t lock_before = CM_LOCK;

	if (g_pllb_up && ndiv == g_arm_ndiv && frac == g_arm_frac && pre == g_arm_pre &&
	    div == g_arm_div)
		return arm_khz(); /* the rate in use: no hold */

	CM_PLLB = CM_PASSWORD | CM_PLLB_HOLDARM_SET;
	udelay(1);
	bool changed = pllb_set(ndiv, frac, pre, div);
	uint32_t lock_us = pllb_lock_wait(changed);
	bool locked = lock_us != 0;
	uint32_t old_us = 1; /* the old rate's relock after a failed change */
	uint32_t lock_after = CM_LOCK;
	if (locked) {
		g_arm_ndiv = ndiv;
		g_arm_frac = frac;
		g_arm_pre = pre;
		g_arm_div = div;
	} else {
		pllb_set(g_arm_ndiv, g_arm_frac, g_arm_pre, g_arm_div);
		/* also the old channel divider, which pllb_set skipped */
		A2W_PLLB_ARM = A2W_PASSWORD | g_arm_div;
		CM_PLLB = CM_PASSWORD | CM_PLLB_HOLDARM_SET | CM_PLLB_LOADARM_SET;
		CM_PLLB = CM_PASSWORD | CM_PLLB_HOLDARM_SET;
		/*
		 * The old rate must lock again before the hold goes (#127). If it
		 * does not either, a second 10 ms; after that the channel is
		 * released anyway (the cores cannot stay stopped), with an error
		 * line that says so.
		 */
		old_us = pllb_lock_wait(true);
		if (!old_us)
			old_us = pllb_lock_wait(false);
	}
	CM_PLLB = CM_PASSWORD;
	g_lock_us = lock_us;
	g_lock_changed = changed;
	if (g_core != CORE_NOM && arm_khz() <= ARM_NOM_MHZ * 1000u && pmic_core_set(CORE_NOM)) {
		g_core = CORE_NOM;
		if (!g_arm_quiet)
			printf("arm: core 1200 mV\n");
	}
	if (g_arm_quiet && locked)
		return arm_khz();
	printf("%sarm: clock %u MHz %s (ndiv %u frac %05X%s div %u, %s %u us), CM_LOCK %08X -> %08X, "
	       "CTRL %08X FRAC %08X ARM %08X, now %u kHz\n",
	       locked ? "" : "err ", mhz, locked ? "set" : "NOT LOCKED, old clock back", ndiv, frac,
	       pre ? " x2" : "", div,
	       changed ? "PLLB relocked in" : "divider only, held", lock_us, lock_before, lock_after,
	       A2W_PLLB_CTRL, A2W_PLLB_FRAC, A2W_PLLB_ARM, arm_khz());
	if (!locked && !old_us)
		printf("err arm: PLLB not locked at the old clock either after 20 ms (CM_LOCK %08X), "
		       "ARM channel released anyway\n", CM_LOCK);
	return arm_khz();
}

/*
 * The monitor's armsw LO HI N (rof #127): switch between LO and HI MHz N
 * times as the governor does, and sum up the relock times. PLLB is set up
 * first if the ARM has not been started.
 */
void arm_switch_test(uint32_t lo, uint32_t hi, uint32_t n) {
	if (!g_pllb_up)
		arm_clock();
	uint32_t fails = 0, relocks = 0, lmin = ~0u, lmax = 0, held = 0, hmax = 0;
	g_arm_quiet = true;
	for (uint32_t i = 0; i < 2 * n; i++) {
		arm_set_mhz(i & 1 ? lo : hi);
		if (!g_lock_us) {
			fails++;
		} else if (g_lock_changed) {
			relocks++;
			lmin = g_lock_us < lmin ? g_lock_us : lmin;
			lmax = g_lock_us > lmax ? g_lock_us : lmax;
		} else {
			held++;
			hmax = g_lock_us > hmax ? g_lock_us : hmax;
		}
	}
	g_arm_quiet = false;
	printf("armsw: %u switches %u/%u MHz: %u PLLB relocks (%u-%u us), %u divider only (held up to %u us), "
	       "%u not locked; now %u kHz\n",
	       2 * n, lo, hi, relocks, relocks ? lmin : 0, lmax, held, hmax, fails, arm_khz());
	if (!fails)
		printf("ok armsw\n");
}

/* one 16 MB window: ARM address arm -> bus address bus */
static void arm_map(uint32_t bus, uint32_t arm) {
	(&ARM_TRANSLATE)[arm >> 24] = bus >> 21;
}

bool arm_start(bool aarch64) {
	if (!g_sdram_up) {
		printf("err arm: SDRAM not set up\n");
		return false;
	}
	/*
	 * The SDRAM up to the peripherals at 0x3f000000, the peripherals
	 * there. The ARM's own memory ends at g_arm_mem (MBOX_ARM_MEM_SIZE,
	 * what the mailbox and the devicetree tell it); the windows above it
	 * are the VideoCore's part with the framebuffer (mbox.c FB_BASE),
	 * which U-Boot and Redox draw into, as under start.elf. Without them
	 * their writes went nowhere (Pi test row 447). 63 windows on 1 GB,
	 * 32 on 512 MB.
	 */
	uint32_t top = g_ram_bytes < ARM_PERIPH_ARM ? g_ram_bytes : ARM_PERIPH_ARM;
	for (uint32_t i = 0; i < top >> 24; i++)
		arm_map(ARM_MEMORY_BASE + i * 0x1000000u, i * 0x1000000u);
	arm_map(ARM_PERIPH_BUS, ARM_PERIPH_ARM);

	uint32_t id = ARM_ID;
	/*
	 * APROT: mark every ARM access as system mode. Upstream used
	 * APROTPASS (the ARM's user/system bit passed 1:1), and then user-mode
	 * (EL0) accesses to the ARM control block, e.g. the mailbox, read 0
	 * and their writes are dropped. Redox's rpi-firmwared talks to the
	 * mailbox from EL0, as it does under start.elf (Pi test rows 399, 402).
	 */
	ARM_CONTROL0 |= 0x008 | ARM_C0_APROTSYST | ARM_C0_SIZ1G | ARM_C0_FULLPERI |
	                (aarch64 ? ARM_C0_AARCH64 : 0);
	ARM_CONTROL1 |= ARM_C1_PERSON;

	arm_clock();
	if (arm_start_mhz)
		arm_set_mhz(arm_start_mhz); /* before the ARM runs: no core is held */
	if (!arm_power_on())
		return false;
	/* answer the mailbox (memory, revision, MAC, clocks) once the ARM runs */
	mbox_start();

	/* bridge: out of reset, cycle the response bits, then let it run */
	arm_release_reset();
	for (uint32_t i = 0; i < sizeof bresp_tab; i++) {
		ARM_CONTROL0 = (ARM_CONTROL0 & ~(ARM_C0_BRESP1 | ARM_C0_BRESP2)) | bresp_tab[i];
		udelay(30);
	}
	arm_release_reset();
	printf("ok arm %s, ARM_ID %08X, C0 %08X, PM_PROC %08X, entry ARM 0 = bus %08X\n",
	       aarch64 ? "aarch64" : "aarch32", id, ARM_CONTROL0, PM_PROC, ARM_MEMORY_BASE);
	udelay(2000); /* let the line leave before the ARM prints */
	ARM_CONTROL1 &= ~ARM_C1_REQSTOP;
	udelay(300);
	return true;
}
