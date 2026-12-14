/*
 * redox-rpi bootcode: load armstub8, the kernel and the devicetree from
 * the SD card's FAT partition and start the ARM in AArch64 (#230 M2/M3).
 * Used by the monitor's boot64 command and by the release build (BOOT=1).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "hw.h"
#include "armstub8-builtin.h"
#if NETBOOT
#include "lan78xx.h"
#include "net.h"
#endif

#ifndef BOOT_CONFIG
#define BOOT_CONFIG "config.txt"
#endif

uint32_t crc32(const volatile uint8_t *p, uint32_t n) {
	uint32_t crc = 0xffffffffu;
	while (n--) {
		crc ^= *p++;
		for (int k = 0; k < 8; k++)
			crc = (crc >> 1) ^ (0xedb88320u & -(crc & 1));
	}
	return ~crc;
}

/*
 * boot64 [KERNEL [DTB]]: start the ARM in AArch64 from the FAT partition, as
 * Broadcom's start.elf does, reading the keys of config.txt that matter for
 * that (config.c, rof #48), so a card made for start.elf boots unchanged:
 *   armstub   armstub= or the card's armstub8-redox.bin / armstub8.bin,
 *             else the built-in armstub8, at ARM 0
 *   kernel    KERNEL, else kernel= (default kernel8.img), at ARM 0x80000
 *   dtb       DTB, else device_tree=, else redox-3bp.dtb / redox-zero2w.dtb
 *             if the card has it (overlays merged by make-dtb.sh), else
 *             Broadcom's devicetree for the board, at ARM 0x2000000; then
 *             config.txt's dtoverlay= lines applied on the VPU (dt.c),
 *             /memory set, /chosen bootargs from the first line of
 *             cmdline.txt (cmdline=)
 *   initrd    config.txt's initramfs line (else a file called initramfs),
 *             at ARM 0x2100000, and /chosen linux,initrd-start/-end, as
 *             start.elf does for "initramfs NAME followkernel" (#31)
 * DTB "-" skips the devicetree. DTB "@N" (hex size) uses the N bytes
 * already at ARM 0x2000000, sent over serial with "l c2000000 N C" (the
 * monitor passes the size as dtb_in_mem; no initramfs then). Returns only
 * on an error; on success the VPU stays in mbox_serve().
 */
#define B64_STUB 0xc0000000u
#define B64_KERNEL 0xc0080000u
#define B64_DTB 0xc2000000u
#define B64_INITRD 0xc2100000u
#define B64_ARM(bus) ((bus) - 0xc0000000u)
#define BOARD_ZERO2W 0x12u /* board type, revision bits 4..11 */
#define B64_MEM_SIZE MBOX_ARM_MEM_SIZE
#define B64_DTB_ROOM (B64_INITRD - B64_DTB) /* 1 MB for the devicetree to grow in */

/*
 * Network boot (NETBOOT=1, rof #121 N6): the files come over TFTP instead
 * of from the SD card, which then holds only bootcode.bin. USB and the
 * Ethernet chip come up (the LAN7800 on the Pi 3B+, the RTL8152 of the
 * Ethernet/USB hub HAT on the Zero 2 W, #118), DHCP gives the address and the server (option 66 as
 * an IP, else the reply's next server, else the DHCP server; the build's
 * TFTP_SERVER= instead when set), and every file boot64 reads is
 * fetched from there: first in a directory named after the board serial
 * in 8 hex digits ("1a2b3c4d/config.txt"), as Broadcom's network boot
 * does, else from the server's root; the build's TFTP_DIR= names one
 * directory instead. Without a network or a DHCP answer
 * boot64 falls back to the SD card. Before the ARM starts, the Ethernet
 * chip is stopped and the USB root port reset, so the kernel's USB driver finds them
 * as after power-on (net_stop).
 */
#if NETBOOT
static bool g_net;        /* the files come over TFTP */
static uint32_t g_server; /* the TFTP server */
static char g_prefix[40]; /* "1a2b3c4d/", the build's TFTP_DIR= and "/", or "" */
/* 16 KB blocks come as 12 IP fragments: one round trip per 16 KB with a
 * lock-step server (tftpd-hpa). On the 3B+ (Test 932) 16384 gave 15.75
 * MB/s against 14.35 at 8192 and saved about 440 ms of a release boot;
 * 24576 and up lost every block (timeout after 0 bytes): the burst no
 * longer fits the LAN7800's receive FIFO while we drain one frame per
 * bulk transfer (#120) */
#ifndef TFTP_BLKSIZE
#define TFTP_BLKSIZE 16384u
#endif
#ifndef TFTP_WINDOW
#define TFTP_WINDOW 1u
#endif
#ifndef TFTP_PORT
#define TFTP_PORT 69u
#endif
/* tftp_blksize= and tftp_window= in config.txt change them for the
 * files after config.txt (#120) */
static uint32_t g_tftp_blk = TFTP_BLKSIZE, g_tftp_win = TFTP_WINDOW;

static bool net_start(void) {
	bs_step(15, "network boot: ", "USB and Ethernet");
	uint32_t t0 = timer_us();
	for (int i = 0; i < NT_N; i++)
		g_net_t[i] = t0;
	/*
	 * usb_power_on() pulses the LAN7800's reset, and its PHY starts to
	 * negotiate right away, advertising every mode. Keep that (ETH_NO_PHY)
	 * instead of a PHY reset and a restart: the link is then up about when
	 * USB has found the chip, usually at 1000 Mbit, which also loads
	 * faster (Test 720: 14 against 9.5 MB/s). NET_PHY_RESET=1: the old
	 * way, a restart at 100 Mbit.
	 */
#if NET_PHY_RESET
	net_set_link(0);
#elif NET_NO_LRST
	net_set_link(ETH_NO_PHY | ETH_NO_LRST); /* test: does the lite reset restart the PHY? */
#else
	net_set_link(ETH_NO_PHY);
#endif
	if (!usb_power_on() || !net_dhcp())
		return false;
#ifdef TFTP_SERVER
	/* a fixed server: home routers name themselves as the next server */
	bool ok = false;
	g_server = net_parse_ip(TFTP_SERVER, &ok);
#else
	g_server = net_boot_server();
#endif
	if (!g_server) {
		printf("boot64: the DHCP answer names no server\n");
		return false;
	}
#ifdef TFTP_DIR
	uint32_t k = 0;
	for (const char *q = TFTP_DIR; *q && k < sizeof g_prefix - 2; q++)
		g_prefix[k++] = *q;
	g_prefix[k++] = '/';
	g_prefix[k] = 0;
#else
	static const char hex[] = "0123456789abcdef";
	uint32_t serial = board_serial();
	for (int i = 0; i < 8; i++)
		g_prefix[i] = hex[(serial >> (28 - 4 * i)) & 0xfu];
	g_prefix[8] = '/';
	g_prefix[9] = 0;
#endif
	printf("boot64: network up in %u ms, TFTP server ", (timer_us() - t0) / 1000u);
	net_print_ip(g_server);
	printf("\n");
	/* each step in ms (#156); the PHY negotiates from the end of power on */
	const uint32_t *n = g_net_t;
	printf("boot64: network steps: power %u, USB %u, LAN7800 %u, link %u (%u since the LAN reset), DHCP %u ms\n",
	       (n[NT_POWER] - t0) / 1000u, (n[NT_USB] - n[NT_POWER]) / 1000u, (n[NT_LAN] - n[NT_USB]) / 1000u,
	       (n[NT_LINK] - n[NT_LAN]) / 1000u, (n[NT_LINK] - n[NT_POWER]) / 1000u,
	       (n[NT_DHCP] - n[NT_LINK]) / 1000u);
	bs_step(20, "network boot", 0);
	return true;
}
#endif

/*
 * A file from the boot source (the SD card's FAT partition, or TFTP with
 * NETBOOT=1) to addr: its size; -2 when the source has no such file
 * (nothing printed, the caller decides), -1 on any other error (printed).
 */
static int32_t src_load(const char *name, uint32_t addr, uint32_t max) {
#if NETBOOT
	if (g_net) {
		char path[80];
		uint32_t k = 0;
		for (const char *q = g_prefix; *q; q++)
			path[k++] = *q;
		for (const char *q = name; *q && k < sizeof path - 1; q++)
			path[k++] = *q;
		path[k] = 0;
		int n = net_tftp(g_server, TFTP_PORT, path, (uint8_t *)addr, max, g_tftp_blk, g_tftp_win);
		if (n == -1 && g_tftp_blk > 1468u) {
			/* big blocks come as bursts of IP fragments; if the chip or
			 * the path loses them, one block per frame still works */
			printf("boot64: %s failed with %u-byte blocks, again with 1468\n", path, g_tftp_blk);
			n = net_tftp(g_server, TFTP_PORT, path, (uint8_t *)addr, max, 1468u, g_tftp_win);
		}
		return n;
	}
#endif
	if (fat_size(name) < 0)
		return -2;
	return fat_load(name, addr, max);
}

/* the boot screen (#430): "loading NAME", the bar to pct */
static bool load_one(const char *name, uint32_t addr, uint32_t max, uint32_t pct) {
	bs_step(pct, "loading ", name);
	uint32_t t0 = timer_us();
	int32_t n = src_load(name, addr, max);
	if (n < 0)
		return false;
	uint32_t ms = (timer_us() - t0) / 1000;
#if LOAD_CRC
	/* bit by bit over uncached memory: about 0.5 s for kernel8.img (#44) */
	printf("boot64: %s %u bytes at ARM %08X in %u ms, crc32 %08X\n", name, (uint32_t)n, B64_ARM(addr), ms,
	       crc32((const volatile uint8_t *)addr, (uint32_t)n));
#else
	printf("boot64: %s %u bytes at ARM %08X in %u ms\n", name, (uint32_t)n, B64_ARM(addr), ms);
#endif
	return true;
}

/* n in decimal into d (room for 11 bytes); returns the end */
static char *put_dec(char *d, uint32_t n) {
	char t[10];
	uint32_t k = 0;
	do
		t[k++] = (char)('0' + n % 10);
	while (n /= 10);
	while (k)
		*d++ = t[--k];
	*d = 0;
	return d;
}

/*
 * A large initramfs takes long on the SD card (#34): the newest boot
 * screen line counts the MB and the bar moves from 65 to 74 percent, in
 * steps of 5 percent of the file; the serial console gets a line every
 * 20 percent, so a slow boot does not look hung.
 */
static uint32_t g_load_step;

static void initrd_progress(uint32_t done, uint32_t total) {
	uint32_t part = total / 20 ? total / 20 : 1;
	uint32_t s = done / part;
	if (s == g_load_step || s > 20)
		return;
	g_load_step = s;
	char txt[32], *e = put_dec(txt, done >> 20);
	const char *of = " of ";
	while (*of)
		*e++ = *of++;
	e = put_dec(e, total >> 20);
	*e++ = ' ', *e++ = 'M', *e++ = 'B', *e = 0;
	bs_update(65 + s * 9 / 20, "loading initramfs ", txt);
	if (s % 4 == 0)
		printf("boot64: initramfs %u%%, %s\n", s * 5, txt);
}

/* a failed step: on the boot screen and on the serial line */
static void fail(const char *a, const char *b) {
	printf("err boot64: %s%s\n", a, b ? b : "");
	bs_fail(a, b);
}

/* the board type: bits 4..11 of the board revision */
static uint32_t board_type(void) {
	return (board_revision() >> 4) & 0xffu;
}

/* a file of at most 64 KB into scratch space (the initramfs's place,
 * loaded last); the size, -2 when there is no such file, -1 on an error */
static int32_t load_scratch(const char *name) {
	return src_load(name, B64_INITRD, 0x10000u);
}

/* the first line of cmdline.txt (or cmdline=) into /chosen bootargs */
static bool set_bootargs(struct dt *t, const char *name) {
	int32_t n = load_scratch(name);
	if (n < 0)
		return true; /* none: U-Boot cards have their own command line */
	const char *txt = (const char *)B64_INITRD;
	if (!dt_set_chosen(t, "bootargs", txt, (uint32_t)n))
		return false;
	uint32_t l = 0;
	while (l < (uint32_t)n && txt[l] && txt[l] != '\r' && txt[l] != '\n')
		l++;
	printf("boot64: bootargs from %s, %u bytes\n", name, l);
	return true;
}

/* config.txt's dtoverlay= lines, from overlays/NAME.dtbo */
static bool apply_overlays(struct dt *t, const struct boot_cfg *c) {
	for (uint32_t i = 0; i < c->n_overlays; i++) {
		char path[48] = "overlays/";
		uint32_t k = 9;
		for (const char *q = c->overlay[i]; *q && k < 40; q++)
			path[k++] = *q;
		for (const char *q = ".dtbo"; *q; q++)
			path[k++] = *q;
		path[k] = 0;
		int32_t n = load_scratch(path);
		struct dt o;
		if (n < 0) {
			fail("not found: ", path);
			return false;
		}
		if (!dt_open(&o, (uint8_t *)B64_INITRD, (uint32_t)n, (uint32_t)n) || !dt_apply_overlay(t, &o, c->overlay[i])) {
			fail("could not apply ", path);
			return false;
		}
	}
	return true;
}

/*
 * The initramfs for a direct boot (#31): the file of config.txt's
 * initramfs line; without one, a file called initramfs if the card has it
 * (our cards before #48). Nothing to do when there is none (U-Boot boots).
 * Loaded after the devicetree; /chosen gets its place. False on an error.
 */
static bool load_initrd(struct dt *t, const char *name) {
	bool any = !name[0];
	if (any)
		name = "initramfs";
	bs_step(65, "loading ", name);
	uint32_t t0 = timer_us();
	g_load_step = ~0u; /* so 0 % prints too */
	g_fat_progress = initrd_progress;
#if NETBOOT
	g_tftp_progress = initrd_progress;
#endif
	int32_t n = src_load(name, B64_INITRD, B64_MEM_SIZE - B64_ARM(B64_INITRD));
	g_fat_progress = 0;
#if NETBOOT
	g_tftp_progress = 0;
#endif
	if (any) {
		if (n == -2)
			return true;
		printf("boot64: no initramfs line in config.txt, loaded the file initramfs\n");
	}
	if (n < 0) {
		fail("could not load ", name);
		return false;
	}
	uint32_t ms = (timer_us() - t0) / 1000;
	printf("boot64: %s %u bytes at ARM %08X in %u ms (%u KB/s)\n", name, (uint32_t)n, B64_ARM(B64_INITRD), ms,
	       ms ? (uint32_t)n / ms : 0);
#if LOAD_CRC
	printf("boot64: initramfs crc32 %08X\n", crc32((const volatile uint8_t *)B64_INITRD, (uint32_t)n));
#endif
	if (!dt_set_chosen_u32(t, "linux,initrd-start", B64_ARM(B64_INITRD)) ||
	    !dt_set_chosen_u32(t, "linux,initrd-end", B64_ARM(B64_INITRD) + (uint32_t)n)) {
		fail("no room for the initrd in the devicetree", 0);
		return false;
	}
	return true;
}

/* config.txt (or the build's CONFIG=) into c; none is fine */
static void read_config(struct boot_cfg *c) {
	cfg_defaults(c);
	int32_t n = load_scratch(BOOT_CONFIG);
#if NETBOOT
	if (g_net) {
		/* the board's own directory, else the server's root (not with TFTP_DIR=) */
#ifndef TFTP_DIR
		if (n == -2) {
			g_prefix[0] = 0;
			n = load_scratch(BOOT_CONFIG);
		}
#endif
		printf("boot64: files from the TFTP server's %s%s\n", g_prefix[0] ? "directory " : "root",
		       g_prefix);
	}
#endif
	if (n < 0) {
		printf("boot64: no %s, defaults\n", BOOT_CONFIG);
		cfg_parse(c, "", 0, board_type(), 0, 0);
		con_config(false);
		return;
	}
	cfg_parse(c, (const char *)B64_INITRD, (uint32_t)n, board_type(), GP_LEV0, GP_LEV1);
	con_config(c->uart_2ndstage);
	printf("boot64: %s: kernel %s, initramfs %s, armstub %s, device_tree %s, %u overlays%s\n", BOOT_CONFIG,
	       c->kernel, c->initramfs[0] ? c->initramfs : "-", c->armstub[0] ? c->armstub : "built-in",
	       c->device_tree_set ? (c->device_tree[0] ? c->device_tree : "none") : "default", c->n_overlays,
	       c->arm_64bit ? "" : ", arm_64bit=0 (only 64-bit is supported)");
	if (c->unknown_filters)
		printf("boot64: %u config.txt sections with filters we do not know, skipped\n", c->unknown_filters);
	if (c->temp_limit)
		thermal_set_limit(c->temp_limit);
#if HDMI
	/* the boot screen's title from the card (boot_title= in config.txt) */
	if (bs_config_title((const char *)B64_INITRD, (uint32_t)n))
		printf("boot64: boot screen title from %s\n", BOOT_CONFIG);
#endif
}

/* the armstub: armstub= from config.txt, else the card's armstub8-redox.bin
 * or armstub8.bin (our cards before #48), else the built-in one */
static bool load_armstub(const struct boot_cfg *c) {
	if (c->armstub[0]) {
		if (load_one(c->armstub, B64_STUB, B64_KERNEL - B64_STUB, 30))
			return true;
		fail("not found: ", c->armstub);
		return false;
	}
	static const char *const old[] = {"armstub8-redox.bin", "armstub8.bin"};
	for (uint32_t i = 0; i < 2; i++)
		if (load_one(old[i], B64_STUB, B64_KERNEL - B64_STUB, 30))
			return true;
	volatile uint8_t *d = (volatile uint8_t *)B64_STUB;
	for (uint32_t i = 0; i < sizeof armstub8_builtin; i++)
		d[i] = armstub8_builtin[i];
	printf("boot64: built-in armstub8, %u bytes at ARM 00000000\n", (uint32_t)sizeof armstub8_builtin);
	return true;
}

/*
 * /chosen redox-rpi,diag-ring = <ARM address, bytes> of the display
 * sampler's ring (diag.c, #66), so a reader on Redox or Linux finds it
 * without the mailbox. The ring is above the ARM's memory, so no kernel
 * uses it as RAM.
 */
static bool add_diag_ring(struct dt *t) {
	uint32_t a = B64_ARM(diag_bus_addr()), n = diag_bytes();
	uint8_t v[8] = {a >> 24, a >> 16, a >> 8, a, n >> 24, n >> 16, n >> 8, n};
	int32_t c = dt_add_subnode(t, dt_root(t), "chosen");
	return c >= 0 && dt_setprop(t, c, "redox-rpi,diag-ring", v, sizeof v);
}

/*
 * /psci when the armstub answers PSCI ("PSCI" at 0x100, our armstub8 since
 * rof #40): Redox and Linux then stop and restart the Pi through it, and
 * our bootcode stays off after a SYSTEM_OFF. Without the node the kernel
 * has no way to stop the Pi but to stand still.
 */
static bool add_psci(struct dt *t) {
	const volatile uint8_t *m = (const volatile uint8_t *)(B64_STUB + 0x100);
	if (m[0] != 'P' || m[1] != 'S' || m[2] != 'C' || m[3] != 'I')
		return true;
	static const char compat[] = "arm,psci-1.0\0arm,psci-0.2";
	int32_t p = dt_add_subnode(t, dt_root(t), "psci");
	if (p < 0 || !dt_setprop(t, p, "compatible", compat, sizeof compat) || !dt_setprop_str(t, p, "method", "smc"))
		return false;
	printf("boot64: the armstub answers PSCI, /psci added (method smc)\n");
	/*
	 * "CPON" at 0x108: the stub also answers CPU_ON (rof #161), so the
	 * kernel starts cores 1-3 through PSCI, not the spin table.
	 */
	const volatile uint8_t *c = (const volatile uint8_t *)(B64_STUB + 0x108);
	if (c[0] != 'C' || c[1] != 'P' || c[2] != 'O' || c[3] != 'N')
		return true;
	static const char *const cpu[] = {"cpu@0", "cpu@1", "cpu@2", "cpu@3"};
	int32_t cpus = dt_path(t, "/cpus");
	uint32_t n = 0;
	for (uint32_t i = 0; i < 4; i++) {
		int32_t node = dt_subnode(t, cpus, cpu[i]);
		if (node < 0)
			continue;
		if (!dt_setprop_str(t, node, "enable-method", "psci"))
			return false;
		n++;
	}
	printf("boot64: the armstub answers CPU_ON, enable-method psci on %u cores\n", n);
	return true;
}

/*
 * The devicetree into B64_DTB; *overlays false when it has them already.
 * dtb != NULL (the monitor's boot64 KERNEL DTB) wins, then device_tree=
 * from config.txt, then redox-3bp.dtb / redox-zero2w.dtb (our cards before
 * #48: Broadcom's devicetree with the overlays merged, make-dtb.sh), then
 * Broadcom's devicetree for the board. Returns the size, 0 for none, or
 * -1 on an error.
 */
static int32_t load_dtb(const char *dtb, const struct boot_cfg *c, bool *overlays) {
	*overlays = true;
	if (!dtb && c->device_tree_set) {
		if (!c->device_tree[0])
			return 0;
		dtb = c->device_tree;
	}
	if (!dtb) {
		uint32_t type = board_type();
		printf("boot64: board revision %06X\n", board_revision());
		const char *redox = type == BOARD_ZERO2W ? "redox-zero2w.dtb" : "redox-3bp.dtb";
		bs_step(60, "loading ", redox);
		int32_t n = src_load(redox, B64_DTB, B64_DTB_ROOM);
		if (n > 0) {
			*overlays = false;
			printf("boot64: %s %u bytes at ARM %08X, has its overlays already, config.txt's dtoverlay "
			       "lines not applied\n",
			       redox, (uint32_t)n, B64_ARM(B64_DTB));
			return n;
		}
		if (n == -1) {
			fail("could not load ", redox);
			return -1;
		}
		dtb = cfg_board_dtb(type);
	}
	bs_step(60, "loading ", dtb);
	int32_t n = src_load(dtb, B64_DTB, B64_DTB_ROOM);
	if (n < 0) {
		fail("not found: ", dtb);
		return -1;
	}
	printf("boot64: %s %u bytes at ARM %08X\n", dtb, (uint32_t)n, B64_ARM(B64_DTB));
	return n;
}

bool boot64(const char *kernel, const char *dtb, uint32_t dtb_in_mem) {
	if (!g_sdram_up) {
		printf("err boot64: SDRAM not set up\n");
		return false;
	}
	rng_start(); /* its warm-up runs while the files load */
	/* the Zero 2 W's BCM2710A1 is rated for 1000 MHz; at 1200 MHz, with no
	 * core voltage control, Redox crashed under load (an instruction
	 * abort at PC 0 while logging in, right after the governor's switch).
	 * Its core regulator goes to forced PWM and the voltage for the top
	 * rate now, before the ARM starts; then the voltage follows the clock
	 * (rof #139). Without the regulator the clock stays at 600 MHz. */
	if (board_type() == BOARD_ZERO2W) {
		if (arm_max_mhz > 1000u)
			arm_max_mhz = 1000u;
		arm_core_dvs = ncp_start(arm_core_code(arm_max_mhz));
		if (!arm_core_dvs) {
			arm_max_mhz = 600u;
			printf("err boot64: Zero 2 W without core voltage control, ARM clock at most 600 MHz\n");
		} else {
			printf("boot64: Zero 2 W, ARM clock at most %u MHz, core voltage follows it\n",
			       arm_max_mhz);
		}
	}
#if NETBOOT
	g_net = net_start();
	if (!g_net)
		printf("boot64: no network boot, the SD card instead\n");
#endif
	static struct boot_cfg cfg;
	read_config(&cfg);
	/* arm_freq= (Broadcom's key): the top clock for the governor; the
	 * Zero 2 W's 1000 MHz cap stays on top of it */
	if (cfg.arm_freq) {
		arm_max_mhz = cfg.arm_freq;
		if (board_type() == BOARD_ZERO2W && arm_max_mhz > 1000u)
			arm_max_mhz = 1000u;
		printf("boot64: arm_freq, ARM clock at most %u MHz\n", arm_max_mhz);
	}
#if NETBOOT
	if (g_net && (cfg.tftp_blksize || cfg.tftp_window)) {
		if (cfg.tftp_blksize)
			g_tftp_blk = cfg.tftp_blksize;
		if (cfg.tftp_window)
			g_tftp_win = cfg.tftp_window;
		printf("boot64: TFTP blksize %u, window %u (config.txt)\n", g_tftp_blk, g_tftp_win);
	}
#endif
	if (!kernel)
		kernel = cfg.kernel;
	if (!load_armstub(&cfg))
		return false;
	if (!load_one(kernel, B64_KERNEL, B64_DTB - B64_KERNEL, 45)) {
		fail("not found: ", kernel);
		return false;
	}
	volatile uint32_t *stub = (volatile uint32_t *)B64_STUB;
	stub[0xfc / 4] = B64_ARM(B64_KERNEL); /* kernel_entry32 */
	stub[0xf8 / 4] = 0;                   /* dtb_ptr32 */
	if (dtb && dtb[0] == '-' && !dtb[1]) {
		printf("boot64: no devicetree\n");
	} else {
		int32_t n;
		bool overlays = false;
		if (dtb_in_mem) {
			n = (int32_t)dtb_in_mem;
			printf("boot64: devicetree in memory, %u bytes, crc32 %08X\n", dtb_in_mem,
			       crc32((const volatile uint8_t *)B64_DTB, dtb_in_mem));
		} else {
			n = load_dtb(dtb, &cfg, &overlays);
			if (n < 0)
				return false;
		}
		if (n > 0) {
			struct dt t;
			if (!dt_open(&t, (uint8_t *)B64_DTB, (uint32_t)n, B64_DTB_ROOM) ||
			    (overlays && !apply_overlays(&t, &cfg)) || !dt_set_memory(&t, 0, B64_MEM_SIZE) ||
			    !set_bootargs(&t, cfg.cmdline) || (!dtb_in_mem && !load_initrd(&t, cfg.initramfs)) ||
			    !add_psci(&t) || !add_diag_ring(&t)) {
				fail("devicetree: see the serial line", 0);
				return false;
			}
			dt_finish(&t);
			stub[0xf8 / 4] = B64_ARM(B64_DTB);
			printf("boot64: devicetree %u bytes at ARM %08X, memory 0-%08X\n", dt_size(&t), B64_ARM(B64_DTB),
			       B64_MEM_SIZE);
		} else {
			printf("boot64: device_tree= is empty, no devicetree\n");
		}
	}
	sd_off();
#if NETBOOT
	if (g_net)
		net_stop();
#endif
	if (cfg.diag_period) {
		diag_start(cfg.diag_period | (cfg.diag_axi ? DIAG_AXI : 0));
		printf("boot64: display sampler on, every %u us%s, ring at %08X\n", cfg.diag_period,
		       cfg.diag_axi ? ", AXI counters" : "", diag_bus_addr());
	}
	bs_step(75, "starting the ARM", 0);
	/* printed before the start: the ARM's first line came in the middle of
	 * it otherwise (Pi test 466: "rpi-boot-stub: devicok boot64") */
	printf("ok boot64, the serial line is the ARM's now\n");
	arm_start_mhz = arm_max_mhz; /* full speed from the first instruction (#44) */
	if (arm_start(true))
		mbox_serve();
	printf("err boot64: the ARM did not start\n");
	fail("the ARM did not start", 0);
	return false;
}
