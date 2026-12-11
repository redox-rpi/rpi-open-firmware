/*
 * Test driver for mbox.c in the resim VC4 simulator (vc4emul), run by
 * mbox-sim.sh once for the release build (MBOX_TRACE=0) and once for the
 * debug build (MBOX_TRACE=1). mbox.c is included, so its static functions
 * can be called: property() answers a request buffer that lies in the
 * simulator's memory, beat() is the "alive" line of mbox_serve().
 *
 * Output goes to resim's mini UART (GPIO 14 alt 5, AUX enabled), the only
 * serial port resim models; printf is the bootcode's own printf.c.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "mbox.c"

#define REQ 0x00800000u /* the ARM's request buffer, 8 MiB into its memory */

void uart_putc(char c) {
	*(volatile uint32_t *)0x7e215040u = (uint8_t)c;
}

void udelay(uint32_t us) {
	(void)us;
}

bool usb_power_on(void) {
	return true;
}

void sd_pullups(void) {
}

uint32_t arm_khz(void) {
	return 1200000;
}

uint32_t arm_max_mhz = 1400;

uint32_t arm_set_mhz(uint32_t mhz) {
	return mhz;
}

/* the diag sampler (#66) is not simulated here */
void diag_poll(void) {}
void diag_start(uint32_t period_us) {
	(void)period_us;
}
uint32_t diag_bus_addr(void) {
	return 0;
}
uint32_t diag_bytes(void) {
	return 0;
}

/* thermal.c (#108) is not simulated here */
void thermal_poll(void) {}
int32_t thermal_mc(void) {
	return 47000;
}
uint32_t thermal_flags(void) {
	return 0;
}
int32_t thermal_limit_mc(void) {
	return 85000;
}
uint32_t thermal_set_arm_mhz(uint32_t mhz) {
	return arm_set_mhz(mhz);
}

/* sdram.c is not linked: the 1 GB split, as before sdram_init() */
uint32_t g_ram_bytes = 0x40000000u, g_arm_mem = 0x40000000u - VC_MEM;
/* sdram.c's vc_fb_max() for the RAM size the case sets: 15 MB on 1 GB, 30 MB on 512 MB (gpu_mem=32) */
uint32_t vc_fb_max(void) {
	uint32_t end = g_ram_bytes < ARM_VISIBLE_TOP ? g_ram_bytes : ARM_VISIBLE_TOP;
	if (end > VC_SCRATCH)
		end = VC_SCRATCH;
	return end > VC_FB ? end - VC_FB : 0;
}

int main(void) {
	*(volatile uint32_t *)0x7e200004u = 2u << 12; /* GPFSEL1: GPIO 14 alt 5 */
	*(volatile uint32_t *)0x7e215004u = 1;        /* AUX_ENABLES: mini UART */
	printf("mbox-sim: start, MBOX_TRACE=%u\n", MBOX_TRACE);

	/* board revision (answered) and EDID block 0 (not answered yet) */
	volatile uint32_t *b = (volatile uint32_t *)(ALIAS_UNCACHED | REQ);
	static const uint32_t req[] = {
		0, 0,                   /* size, code */
		0x00010002, 4, 0, 0,    /* board revision */
		0x00030020, 8, 4, 0, 0, /* EDID block 0 */
		0,                      /* end */
	};
	for (unsigned i = 0; i < sizeof req / sizeof req[0]; i++)
		b[i] = req[i];
	b[0] = sizeof req;
	property(REQ);
	printf("RESULT code %08X revision-tag %08X edid-tag %08X\n", b[1], b[4], b[8]);

	/* a buffer that is too small: an error, printed in every build */
	b[0] = 5;
	property(REQ);

	/* the alive line: not before 10 s, then once */
	g_next_beat = 10000000u;
	beat(5000000u);
	beat(10000000u);
	beat(15000000u);

	/*
	 * Double buffering (#134): 1920x1080 with a virtual 1920x2160 at
	 * 32 bit. 1 GB board: 15 MB room, refused, the old virtual size stays.
	 * 512 MB board (Zero 2 W): 28 MB room, taken; the offset pans to the
	 * second half, past it is refused.
	 */
	static const uint32_t fb[] = {
		0, 0,
		0x00048003, 8, 8, 1920, 1080, /* [2] physical size */
		0x00048004, 8, 8, 1920, 2160, /* [7] virtual size */
		0x00048005, 4, 4, 32,         /* [12] depth */
		0x00040001, 8, 4, 16, 0,      /* [16] allocate */
		0,
	};
	for (int ram = 0; ram < 2; ram++) {
		if (ram) {
			g_ram_bytes = 0x20000000u;
			g_arm_mem = g_ram_bytes - VC_MEM;
		}
		for (unsigned i = 0; i < sizeof fb / sizeof fb[0]; i++)
			b[i] = fb[i];
		b[0] = sizeof fb;
		property(REQ);
		printf("FB%u virtual %ux%u base %08X size %08X\n", ram ? 512 : 1024, b[10], b[11], b[19], b[20]);
	}
	static const uint32_t pan[] = {
		0, 0,
		0x00048009, 8, 8, 0, 1080, /* [2] virtual offset */
		0,
	};
	for (unsigned y = 1080; y <= 1081; y++) {
		for (unsigned i = 0; i < sizeof pan / sizeof pan[0]; i++)
			b[i] = pan[i];
		b[6] = y;
		b[0] = sizeof pan;
		property(REQ);
		printf("PAN %u -> %u,%u\n", y, b[5], b[6]);
	}
	/* wait for vsync (#152): answered with one word; no display here, so at once */
	static const uint32_t vs[] = {
		0, 0,
		0x0004800e, 4, 4, 0x55, /* [2] wait for vsync, value overwritten */
		0,
	};
	for (unsigned i = 0; i < sizeof vs / sizeof vs[0]; i++)
		b[i] = vs[i];
	b[0] = sizeof vs;
	property(REQ);
	printf("VSYNC code %08X len %08X value %08X\n", b[1], b[4], b[5]);

	printf("mbox-sim: end\n");
	return 0;
}
