/*
 * start4-mon: start a VPU ELF that the monitor loaded into SDRAM, the way
 * the EEPROM bootloader starts start4.elf (rpi-open-firmware #170 step 3).
 *
 *   elf A N        check the ELF at A (N bytes) and list its segments
 *   boot A N [W]   check, copy each LOAD segment to its address, zero the
 *                  rest of it, set the bootloader-state word, then jump to
 *                  the entry with the registers the bootloader gave us.
 *                  W: watchdog seconds after the jump (default 15, max 16;
 *                  0 = watchdog off, only with a person at the Pi)
 *
 * What the bootloader does that we repeat (from start4-hello, test 1361):
 * r0 = entry, r1..r5 as we got them, and word 1 of the "BSTA" marker in
 * section .text.bootloader_state = 0x40000 (state block at 0xc0040000).
 * The state block itself is still in RAM: the monitor never writes there,
 * and segments below 32 MB are refused.
 *
 * New code. SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include "start4.h"

#ifdef HOST
#include "host-mem.h"
#define LOW_LIMIT 0u            /* the fake RAM sits at 16 MB */
#else
#define MEM32(a) (*(volatile uint32_t *)(a))
#define MEM8(a) (*(volatile uint8_t *)(a))
#define LOW_LIMIT 0x02000000u   /* bootloader rule: nothing below 32 MB */
#endif

#define RAM_TOP 0x3f000000u            /* VPU view of SDRAM ends below this */
#define MON_BASE 0x04000000u           /* our own image (linker.ld), 1 MB */
#define MON_SIZE 0x00100000u
#define PT_LOAD 1
#define EM_VC 137                      /* Broadcom VideoCore */

uint32_t entry_regs[6];               /* set by hello_main() */

static uint32_t rd32(uint32_t a) {
	return (uint32_t)MEM8(a) | (uint32_t)MEM8(a + 1) << 8 |
	       (uint32_t)MEM8(a + 2) << 16 | (uint32_t)MEM8(a + 3) << 24;
}
static uint32_t rd16(uint32_t a) {
	return (uint32_t)MEM8(a) | (uint32_t)MEM8(a + 1) << 8;
}
static int overlap(uint32_t a, uint32_t an, uint32_t b, uint32_t bn) {
	return a < b + bn && b < a + an;
}
static uint32_t phys(uint32_t v) { return v & 0x3fffffffu; }
static uint32_t uncached(uint32_t p) { return p | 0xc0000000u; }

static void fail(const char *m, int seg) {
	puts_("err ");
	puts_(m);
	if (seg >= 0) {
		puts_(" in segment ");
		hex8_(seg);
	}
	puts_("\n");
}

/* find section .text.bootloader_state; its address, or 0 */
static uint32_t find_bsta(uint32_t b, uint32_t len) {
	static const char want[] = ".text.bootloader_state";
	uint32_t shoff = rd32(b + 32), shnum = rd16(b + 48), shstr = rd16(b + 50);
	if (!shoff || rd16(b + 46) != 40 || shstr >= shnum ||
	    shoff > len || shnum * 40 > len - shoff)
		return 0;
	uint32_t so = rd32(b + shoff + shstr * 40 + 16);
	uint32_t ss = rd32(b + shoff + shstr * 40 + 20);
	if (so > len || ss > len - so)
		return 0;
	for (uint32_t i = 0; i < shnum; i++) {
		uint32_t sh = b + shoff + i * 40, nm = rd32(sh);
		uint32_t k = 0;
		if (nm >= ss)
			continue;
		while (want[k] && nm + k < ss && MEM8(b + so + nm + k) == (uint8_t)want[k])
			k++;
		if (!want[k] && nm + k < ss && MEM8(b + so + nm + k) == 0 && rd32(sh + 20) >= 8)
			return rd32(sh + 12);
	}
	return 0;
}

/* check (and with go != 0 copy) the ELF; returns the entry, or 0 */
static uint32_t elf_load(uint32_t b, uint32_t len, int go, int verbose) {
	if (len < 52 || rd32(b) != 0x464c457fu || MEM8(b + 4) != 1 || MEM8(b + 5) != 1 ||
	    rd16(b + 16) != 2 || rd16(b + 18) != EM_VC) {
		fail("not a 32-bit VideoCore ELF", -1);
		return 0;
	}
	uint32_t entry = rd32(b + 24), phoff = rd32(b + 28);
	uint32_t phnum = rd16(b + 44);
	if (rd16(b + 42) != 32 || phnum == 0 || phoff > len || phnum * 32 > len - phoff) {
		fail("bad program header table", -1);
		return 0;
	}
	uint32_t bsta = find_bsta(b, len), bsta_dst = 0, entry_ok = 0, nload = 0;
	/* pass 0 checks everything, pass 1 copies */
	for (int pass = 0; pass < (go ? 2 : 1); pass++) {
		for (uint32_t i = 0; i < phnum; i++) {
			uint32_t ph = b + phoff + i * 32;
			if (rd32(ph) != PT_LOAD)
				continue;
			uint32_t off = rd32(ph + 4), va = rd32(ph + 8);
			uint32_t fsz = rd32(ph + 16), msz = rd32(ph + 20), p = phys(va);
			if (pass == 0) {
				if (off > len || fsz > len - off || fsz > msz) {
					fail("file range", (int)i);
					return 0;
				}
				if (p + 1 <= LOW_LIMIT || p > RAM_TOP || msz > RAM_TOP - p) {
					fail("address out of range", (int)i);
					return 0;
				}
				if (overlap(p, msz, MON_BASE, MON_SIZE)) {
					fail("overlaps the monitor", (int)i);
					return 0;
				}
				if (overlap(p, msz, phys(b), len)) {
					fail("overlaps the loaded file", (int)i);
					return 0;
				}
				if (phys(entry) >= p && phys(entry) - p < fsz)
					entry_ok = 1;
				if (bsta && phys(bsta) >= p && phys(bsta) + 8 <= p + fsz)
					bsta_dst = uncached(phys(bsta));
				nload++;
				if (verbose) {
					puts_("seg ");
					hex8_(i);
					puts_(" vaddr ");
					hex8_(va);
					puts_(" file ");
					hex8_(fsz);
					puts_(" mem ");
					hex8_(msz);
					puts_("\n");
				}
			} else {
				uint32_t d = uncached(p);
				for (uint32_t k = 0; k < fsz; k++)
					MEM8(d + k) = MEM8(b + off + k);
				for (uint32_t k = fsz; k < msz; k++)
					MEM8(d + k) = 0;
				wdog_feed();
			}
		}
		if (pass == 0) {
			if (!nload) {
				fail("no LOAD segment", -1);
				return 0;
			}
			if (!entry_ok) {
				fail("entry not in a loaded segment", -1);
				return 0;
			}
			if (verbose) {
				puts_("bsta ");
				if (bsta_dst) {
					hex8_(bsta);
				} else {
					puts_("none (no .text.bootloader_state)");
				}
				puts_("\n");
			}
		}
	}
	if (go && bsta_dst) {
		if (rd32(bsta_dst) != 0x41545342u) {
			fail("BSTA marker not found after copy", -1);
			return 0;
		}
		MEM32(bsta_dst + 4) = 0x00040000u;
	}
	return entry;
}

void cmd_elf(uint32_t b, uint32_t len) {
	uint32_t e = elf_load(b, len, 0, 1);
	if (!e)
		return;
	puts_("ok elf entry ");
	hex8_(e);
	puts_("\n");
}

#ifndef HOST
typedef void (*vpu_entry)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
#endif

void cmd_boot(uint32_t b, uint32_t len, uint32_t wdog_s) {
	if (wdog_s > 16) {
		fail("watchdog seconds 0..16", -1);
		return;
	}
	uint32_t e = elf_load(b, len, 1, 0);
	if (!e)
		return;
	puts_("ok boot entry ");
	hex8_(e);
	puts_(wdog_s ? " watchdog on\n" : " watchdog off\n");
#ifdef HOST
	return;
#else
	delay_us(20000);   /* let the UART FIFO drain */
	wdog_set(wdog_s);
	((vpu_entry)e)(e, entry_regs[1], entry_regs[2], entry_regs[3],
		       entry_regs[4], entry_regs[5]);
	puts_("err the started code returned\n");
#endif
}
