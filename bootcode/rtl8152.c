/*
 * rtl8152.c: the Realtek RTL8152 USB 10/100 Ethernet chip, as on the
 * Ethernet/USB hub HATs for the Zero 2 W, for network boot (rof #118 N3).
 *
 * Register access over one vendor control request, chip setup, MAC address
 * from the chip's efuse, link, and frames over the bulk endpoints. The
 * chip packs several received frames into one bulk IN transfer (RX
 * aggregation); one 32 KB read takes them all, and rtl8152_recv_ref()
 * hands them out one by one. The read goes on after a NAK in the middle
 * of a burst (usb_bulk_in_burst), so a burst is never cut in two: that
 * is where U-Boot's driver lost the HAT (Tests 698, 858).
 *
 * Chip versions 4C00 and 4C10 (RTL8152, RTL8152B); not the RTL8153.
 * Ported in trimmed form from redox-rpi's dwc2d RTL8152 driver
 * (patches/base/0020 in redox-rpi, written with FreeBSD's if_ure,
 * BSD-2-Clause, as reference for the register map and the order of the
 * steps), which runs on the same HAT under Redox.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "hw.h"
#include "rtl8152.h"
#include "usb.h"
#include <stddef.h>

void *memcpy(void *dst, const void *src, size_t n); /* libc.c */

#define REQ_REGISTER 0x05u
#define MCU_PLA 0x0100u
#define MCU_USB 0x0000u
#define BYTE_EN_DWORD 0xffu
#define BYTE_EN_WORD 0x33u
#define BYTE_EN_BYTE 0x11u
#define BYTE_EN_SIX_BYTES 0x3fu

/* PLA registers */
#define PLA_IDR 0xc000u
#define PLA_RCR 0xc010u
#define PLA_RXFIFO_CTRL0 0xc0a0u
#define PLA_RXFIFO_CTRL1 0xc0a4u
#define PLA_RXFIFO_CTRL2 0xc0a8u
#define PLA_FMC 0xc0b4u
#define PLA_TEREDO_CFG 0xc0bcu
#define PLA_MAR0 0xcd00u
#define PLA_MAR4 0xcd04u
#define PLA_BACKUP 0xd000u
#define PLA_TEREDO_TIMER 0xd2ccu
#define PLA_REALWOW_TIMER 0xd2e8u
#define PLA_LED_FEATURE 0xdd92u
#define PLA_GPHY_INTR_IMR 0xe022u
#define PLA_MAC_PWR_CTRL 0xe0c0u
#define PLA_WDT6_CTRL 0xe428u
#define PLA_TCR0 0xe610u
#define PLA_TCR1 0xe612u
#define PLA_TXFIFO_CTRL 0xe618u
#define PLA_CR 0xe813u
#define PLA_CRWECR 0xe81cu
#define PLA_PHY_PWR 0xe84cu
#define PLA_OOB_CTRL 0xe84fu
#define PLA_CPCR 0xe854u
#define PLA_MISC_1 0xe85au
#define PLA_OCP_GPHY_BASE 0xe86cu
#define PLA_SFF_STS_7 0xe8deu
#define PLA_PHYSTATUS 0xe908u

/* USB registers */
#define USB_USB_CTRL 0xd406u
#define USB_TX_AGG 0xd40au
#define USB_RX_BUF_TH 0xd40cu
#define USB_PM_CTRL_STATUS 0xd432u
#define USB_TX_DMA 0xd434u
#define USB_UPS_CTRL 0xd800u

/* PHY registers through the OCP window */
#define OCP_ALDPS_CONFIG 0x2010u
#define OCP_BASE_MII 0xa400u
#define OCP_ALDPS_STATE 0xe000u
#define MII_BMCR 0u
#define MII_ANAR 4u

#define RCR_AAP 0x01u
#define RCR_APM 0x02u
#define RCR_AM 0x04u
#define RCR_AB 0x08u
#define RCR_ACPT_ALL (RCR_AAP | RCR_APM | RCR_AM | RCR_AB)
#define RXFIFO_THR1_NORMAL 0x00080002u
#define RXFIFO_THR2_HIGH 0x38u
#define RXFIFO_THR3_HIGH 0x48u
#define TXFIFO_THR_NORMAL 0x00400008u
#define FMC_FCR_MCU_EN 0x0001u
#define WDT6_SET_MODE 0x0010u
#define TCR0_AUTO_FIFO 0x0080u
#define VERSION_MASK 0x7cf0u
#define VERSION_4C00 0x4c00u
#define VERSION_4C10 0x4c10u
#define CR_RST 0x10u
#define CR_RE 0x08u
#define CR_TE 0x04u
#define CRWECR_NORMAL 0x00u
#define CRWECR_CONFIG 0xc0u
#define NOW_IS_OOB 0x80u
#define LINK_LIST_READY 0x02u
#define RXDY_GATED_EN 0x0008u
#define RE_INIT_LL 0x8000u
#define MCU_BORW_EN 0x4000u
#define CPCR_RX_VLAN 0x0040u
#define TEREDO_SEL 0x8000u
#define TEREDO_RS_EVENT_MASK 0x00feu
#define OOB_TEREDO_EN 0x0001u
#define LED_MODE_MASK 0x0700u
#define TX_10M_IDLE_EN 0x0080u
#define PFM_PWM_SWITCH 0x0040u
#define D3_CLK_GATED_EN 0x00004000u
#define MCU_CLK_RATIO 0x07010f07u
#define MCU_CLK_RATIO_MASK 0x0f0f0f0fu
#define GPHY_STS_MSK 0x0001u
#define SPEED_DOWN_MSK 0x0002u
#define SPDWN_RXDV_MSK 0x0004u
#define SPDWN_LINKCHG_MSK 0x0008u
#define PHYSTATUS_FDX 0x0001u
#define PHYSTATUS_LINK 0x0002u
#define PHYSTATUS_100MBPS 0x0008u
#define TX_AGG_MAX_THRESHOLD 0x03u
#define RX_THR_HIGH 0x7a120180u
#define TEST_MODE_DISABLE 0x00000001u
#define TX_SIZE_ADJUST1 0x00000100u
#define POWER_CUT 0x0100u
#define RESUME_INDICATE 0x0001u
#define RX_AGG_DISABLE 0x0010u
#define RX_ZERO_EN 0x0080u
#define ENPDNPS 0x0200u
#define LINKENA 0x0100u
#define DIS_SDSAVE 0x0010u
#define BMCR_AUTOEN 0x1000u
#define BMCR_STARTNEG 0x0200u
#define ANAR_10_100 0x0de1u /* 10/100 half and full, CSMA, pause */

#define RX_HDR 24u
#define RX_LEN_MASK 0x7fffu
#define RX_BUF 32768u /* one bulk IN read: several frames (RX aggregation) */
#define TX_FS (1u << 31)
#define TX_LS (1u << 30)
#define FRAME_MAX 1514u /* without the CRC */

static struct usb_ep g_ep0, g_in, g_out;
static uint32_t g_tog_in, g_tog_out;
static uint8_t g_mac[6];
static uint32_t g_version;
static int g_err; /* the first failed register access since rtl8152_start */
static char g_link[24];
static uint32_t g_rx_len, g_rx_off; /* the aggregate in usb_dma_in(), and where the next frame starts */
static uint32_t g_rx_bad, g_rx_part;

static uint32_t le32(const uint8_t *p) {
	return (uint32_t)(p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24);
}

static void mem_read(uint32_t reg, uint32_t index, uint8_t *b, uint32_t len) {
	struct usb_setup s = {0xc0, REQ_REGISTER, (uint16_t)reg, (uint16_t)index, (uint16_t)len};
	int r = usb_control(&g_ep0, &s, b);
	if (r != (int)len) {
		for (uint32_t i = 0; i < len; i++)
			b[i] = 0;
		if (!g_err)
			g_err = r < 0 ? r : -7;
	}
}

static void mem_write(uint32_t reg, uint32_t index, const uint8_t *b, uint32_t len) {
	struct usb_setup s = {0x40, REQ_REGISTER, (uint16_t)reg, (uint16_t)index, (uint16_t)len};
	int r = usb_control(&g_ep0, &s, (void *)b);
	if (r != (int)len && !g_err)
		g_err = r < 0 ? r : -7;
}

/* the chip reads and writes whole aligned dwords; byte enables in wIndex pick the bytes a write changes */
static uint32_t read4(uint32_t reg, uint32_t space) {
	uint8_t b[4];
	mem_read(reg & ~3u, space, b, 4);
	return le32(b);
}
static uint32_t read2(uint32_t reg, uint32_t space) {
	return (read4(reg, space) >> ((reg & 2u) * 8u)) & 0xffffu;
}
static uint32_t read1(uint32_t reg, uint32_t space) {
	return (read4(reg, space) >> ((reg & 3u) * 8u)) & 0xffu;
}
static void write_part(uint32_t reg, uint32_t space, uint32_t en, uint32_t shift, uint32_t v) {
	v <<= shift * 8u;
	uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
	mem_write(reg & ~3u, space | (en << shift), b, 4);
}
static void write4(uint32_t reg, uint32_t space, uint32_t v) {
	uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
	mem_write(reg, space | BYTE_EN_DWORD, b, 4);
}
static void write2(uint32_t reg, uint32_t space, uint32_t v) {
	write_part(reg, space, BYTE_EN_WORD, reg & 2u, v & 0xffffu);
}
static void write1(uint32_t reg, uint32_t space, uint32_t v) {
	write_part(reg, space, BYTE_EN_BYTE, reg & 3u, v & 0xffu);
}
static void set2(uint32_t reg, uint32_t space, uint32_t bits) {
	write2(reg, space, read2(reg, space) | bits);
}
static void clear2(uint32_t reg, uint32_t space, uint32_t bits) {
	write2(reg, space, read2(reg, space) & ~bits);
}

/* wait up to 1 s until (PLA byte reg & mask) is set (set) or clear */
static bool wait1(uint32_t reg, uint32_t mask, bool set) {
	uint32_t t0 = timer_us();
	while (!g_err) {
		uint32_t v = read1(reg, MCU_PLA);
		if ((set ? v & mask : ~v & mask) == mask)
			return true;
		if (timer_us() - t0 > 1000000u)
			return false;
		udelay(1000);
	}
	return false;
}

/* PHY registers: select the 4 KB page, then reach it at 0xb000 */
static uint32_t ocp_read(uint32_t addr) {
	write2(PLA_OCP_GPHY_BASE, MCU_PLA, addr & 0xf000u);
	return read2((addr & 0x0fffu) | 0xb000u, MCU_PLA);
}
static void ocp_write(uint32_t addr, uint32_t v) {
	write2(PLA_OCP_GPHY_BASE, MCU_PLA, addr & 0xf000u);
	write2((addr & 0x0fffu) | 0xb000u, MCU_PLA, v);
}

/* the PHY's link-down power saving (ALDPS) off */
static void disable_aldps(void) {
	ocp_write(OCP_ALDPS_CONFIG, ENPDNPS | LINKENA | DIS_SDSAVE);
	for (int i = 0; i < 20 && !g_err; i++) {
		udelay(1000);
		if (ocp_read(OCP_ALDPS_STATE) & 0x0100u)
			break;
	}
}

static bool chip_reset(void) {
	write1(PLA_CR, MCU_PLA, CR_RST);
	return wait1(PLA_CR, CR_RST, false);
}

static bool nic_reset(void) {
	set2(PLA_MISC_1, MCU_PLA, RXDY_GATED_EN);
	clear2(PLA_TEREDO_CFG, MCU_PLA, TEREDO_SEL | TEREDO_RS_EVENT_MASK | OOB_TEREDO_EN); /* no wake-up offloads */
	write2(PLA_WDT6_CTRL, MCU_PLA, WDT6_SET_MODE);
	write2(PLA_REALWOW_TIMER, MCU_PLA, 0);
	write4(PLA_TEREDO_TIMER, MCU_PLA, 0);
	write4(PLA_RCR, MCU_PLA, read4(PLA_RCR, MCU_PLA) & ~RCR_ACPT_ALL);
	if (!chip_reset())
		return false;
	write1(PLA_CR, MCU_PLA, 0);
	write1(PLA_OOB_CTRL, MCU_PLA, read1(PLA_OOB_CTRL, MCU_PLA) & ~NOW_IS_OOB);
	clear2(PLA_SFF_STS_7, MCU_PLA, MCU_BORW_EN);
	if (!wait1(PLA_OOB_CTRL, LINK_LIST_READY, true))
		return false;
	set2(PLA_SFF_STS_7, MCU_PLA, RE_INIT_LL);
	if (!wait1(PLA_OOB_CTRL, LINK_LIST_READY, true))
		return false;
	clear2(PLA_CPCR, MCU_PLA, CPCR_RX_VLAN);
	set2(PLA_TCR0, MCU_PLA, TCR0_AUTO_FIFO);
	write4(PLA_RXFIFO_CTRL0, MCU_PLA, RXFIFO_THR1_NORMAL);
	write4(PLA_RXFIFO_CTRL1, MCU_PLA, RXFIFO_THR2_HIGH); /* high speed */
	write4(PLA_RXFIFO_CTRL2, MCU_PLA, RXFIFO_THR3_HIGH);
	write4(PLA_TXFIFO_CTRL, MCU_PLA, TXFIFO_THR_NORMAL);
	return !g_err;
}

/* one-time RTL8152 setup: power, clocks, RX aggregation, then a NIC reset */
static bool chip_init(void) {
	disable_aldps();
	if (g_version == VERSION_4C00)
		clear2(PLA_LED_FEATURE, MCU_PLA, LED_MODE_MASK);
	clear2(USB_UPS_CTRL, MCU_USB, POWER_CUT);
	clear2(USB_PM_CTRL_STATUS, MCU_USB, RESUME_INDICATE);
	set2(PLA_PHY_PWR, MCU_PLA, TX_10M_IDLE_EN | PFM_PWM_SWITCH);
	uint32_t p = read4(PLA_MAC_PWR_CTRL, MCU_PLA) & ~MCU_CLK_RATIO_MASK;
	write4(PLA_MAC_PWR_CTRL, MCU_PLA, p | MCU_CLK_RATIO | D3_CLK_GATED_EN);
	write2(PLA_GPHY_INTR_IMR, MCU_PLA, GPHY_STS_MSK | SPEED_DOWN_MSK | SPDWN_RXDV_MSK | SPDWN_LINKCHG_MSK);
	clear2(USB_USB_CTRL, MCU_USB, RX_AGG_DISABLE | RX_ZERO_EN); /* several frames per bulk IN */
	disable_aldps();
	if (!nic_reset())
		return false;
	write1(USB_TX_AGG, MCU_USB, TX_AGG_MAX_THRESHOLD);
	write4(USB_RX_BUF_TH, MCU_USB, RX_THR_HIGH);
	write4(USB_TX_DMA, MCU_USB, TEST_MODE_DISABLE | TX_SIZE_ADJUST1);
	return !g_err;
}

static bool valid_mac(const uint8_t *m) {
	return !(m[0] & 1u) && (m[0] | m[1] | m[2] | m[3] | m[4] | m[5]);
}

const uint8_t *rtl8152_mac(void) {
	return g_mac;
}
uint32_t rtl8152_version(void) {
	return g_version;
}
const char *rtl8152_link(void) {
	return g_link;
}

/*
 * Bring up the RTL8152 found by usb_probe_root(): configuration, chip
 * setup, reset, MAC address, receive filter, link. One line per step.
 */
bool rtl8152_start(const struct usb_dev *dev, uint32_t link_ms) {
	g_ep0 = dev->ep0;
	g_err = 0;
	g_rx_len = g_rx_off = 0;
	g_link[0] = 0;
	/* configuration 1 is the vendor one (the second is CDC ECM) */
	if (!usb_bulk_endpoints(dev, &g_in, &g_out)) {
		printf("err eth: no bulk endpoints\n");
		return false;
	}
	g_tog_in = g_tog_out = 0; /* DATA0 after SET_CONFIGURATION */
	g_version = read2(PLA_TCR1, MCU_PLA) & VERSION_MASK;
	if (g_err) {
		printf("err eth: RTL8152 register read failed: %d\n", g_err);
		return false;
	}
	if (g_version != VERSION_4C00 && g_version != VERSION_4C10) {
		printf("err eth: RTL815x chip version %04X not supported\n", g_version);
		return false;
	}
	uint8_t idr[8];
	mem_read(PLA_IDR, MCU_PLA, idr, 8); /* from the chip's efuse */
	if (!valid_mac(idr))
		mem_read(PLA_BACKUP, MCU_PLA, idr, 8);
	if (!valid_mac(idr)) { /* as the 3B+: b8:27:eb and the board serial */
		uint32_t serial = board_serial();
		const uint8_t m[6] = {0xb8, 0x27, 0xeb, (uint8_t)(serial >> 16), (uint8_t)(serial >> 8), (uint8_t)serial};
		memcpy(idr, m, 6);
	}
	memcpy(g_mac, idr, 6);
	if (!chip_init() || !chip_reset()) {
		printf("err eth: RTL8152 setup failed (%d)\n", g_err);
		return false;
	}
	idr[6] = idr[7] = 0;
	write1(PLA_CRWECR, MCU_PLA, CRWECR_CONFIG);
	mem_write(PLA_IDR, MCU_PLA | BYTE_EN_SIX_BYTES, idr, 8);
	write1(PLA_CRWECR, MCU_PLA, CRWECR_NORMAL);
	printf("eth: RTL8152 version %04X, endpoints in %u out %u (max packet %u), MAC %02x:%02x:%02x:%02x:%02x:%02x\n",
	       g_version, g_in.ep, g_out.ep, g_in.mps, g_mac[0], g_mac[1], g_mac[2], g_mac[3], g_mac[4], g_mac[5]);

	/* packet filter reset, receiver and transmitter on */
	clear2(PLA_FMC, MCU_PLA, FMC_FCR_MCU_EN);
	set2(PLA_FMC, MCU_PLA, FMC_FCR_MCU_EN);
	clear2(PLA_CPCR, MCU_PLA, CPCR_RX_VLAN);
	write1(PLA_CR, MCU_PLA, read1(PLA_CR, MCU_PLA) | CR_RE | CR_TE);
	clear2(PLA_MISC_1, MCU_PLA, RXDY_GATED_EN);
	/* our address and broadcast only: no multicast during the boot */
	write4(PLA_MAR0, MCU_PLA, 0);
	write4(PLA_MAR4, MCU_PLA, 0);
	write4(PLA_RCR, MCU_PLA, (read4(PLA_RCR, MCU_PLA) & ~RCR_ACPT_ALL) | RCR_APM | RCR_AB);
	if (g_err) {
		printf("err eth: RTL8152 receiver setup failed (%d)\n", g_err);
		return false;
	}

	/* The PHY negotiates from power-on; restart it only when the link is
	 * not up yet, which saves the 2-3 s of a new negotiation. */
	uint32_t t0 = timer_us(), st = read2(PLA_PHYSTATUS, MCU_PLA);
	bool restarted = false;
	if (!(st & PHYSTATUS_LINK)) {
		ocp_write(OCP_BASE_MII + MII_ANAR * 2u, ANAR_10_100);
		uint32_t bmcr = ocp_read(OCP_BASE_MII + MII_BMCR * 2u);
		ocp_write(OCP_BASE_MII + MII_BMCR * 2u, bmcr | BMCR_AUTOEN | BMCR_STARTNEG);
		restarted = true;
	}
	while (!g_err && !(st & PHYSTATUS_LINK) && timer_us() - t0 < link_ms * 1000u) {
		udelay(10000);
		st = read2(PLA_PHYSTATUS, MCU_PLA);
	}
	uint32_t ms = (timer_us() - t0) / 1000u;
	if (g_err || !(st & PHYSTATUS_LINK)) {
		printf("err eth: RTL8152 no link after %u ms (PHYSTATUS %04X, %d)\n", ms, st, g_err);
		return false;
	}
	const char *speed = st & PHYSTATUS_100MBPS ? "100" : "10";
	const char *duplex = st & PHYSTATUS_FDX ? "full" : "half";
	uint32_t k = 0;
	for (const char *q = speed; *q; q++)
		g_link[k++] = *q;
	for (const char *q = " Mbit "; *q; q++)
		g_link[k++] = *q;
	for (const char *q = duplex; *q; q++)
		g_link[k++] = *q;
	g_link[k] = 0;
	printf("eth: link up after %u ms%s, %s duplex\n", ms, restarted ? " (negotiation restarted)" : "", g_link);
	return true;
}

/* before the handover: receiver and transmitter off; Redox's driver resets the chip itself */
void rtl8152_stop(void) {
	g_err = 0;
	write4(PLA_RCR, MCU_PLA, read4(PLA_RCR, MCU_PLA) & ~RCR_ACPT_ALL);
	write1(PLA_CR, MCU_PLA, 0);
	if (g_rx_bad || g_rx_part)
		printf("eth: RTL8152 %u bad frame header(s), %u cut burst(s)\n", g_rx_bad, g_rx_part);
}

/* send one Ethernet frame (destination MAC first, no FCS); 0 or an error */
int rtl8152_send(const void *frame, uint32_t len) {
	static uint8_t b[8 + FRAME_MAX];
	if (len > FRAME_MAX)
		return -2;
	uint32_t n = len < 60u ? 60u : len; /* pad to the Ethernet minimum */
	uint32_t a = n | TX_FS | TX_LS;
	b[0] = (uint8_t)a, b[1] = (uint8_t)(a >> 8), b[2] = (uint8_t)(a >> 16), b[3] = (uint8_t)(a >> 24);
	b[4] = b[5] = b[6] = b[7] = 0;
	memcpy(b + 8, frame, len);
	for (uint32_t i = len; i < n; i++)
		b[8 + i] = 0;
	int r = usb_bulk(&g_out, false, &g_tog_out, b, 8u + n);
	if (r < 0)
		return r;
	if (g_out.mps && (8u + n) % g_out.mps == 0) { /* a full last packet: end the transfer */
		r = usb_bulk(&g_out, false, &g_tog_out, 0, 0);
		if (r < 0)
			return r;
	}
	return 0;
}

/*
 * The next received frame, left in the USB DMA buffer: *frame points at it
 * until the next receive. Returns its length without the CRC, 0 when none
 * is waiting, or a negative error. One bulk IN read brings a burst of
 * frames, each after a 24-byte header and on an 8-byte boundary.
 */
int rtl8152_recv_ref(const uint8_t **frame) {
	const uint8_t *b = usb_dma_in();
	for (;;) {
		if (g_rx_off + RX_HDR <= g_rx_len) {
			uint32_t flen = le32(b + g_rx_off) & RX_LEN_MASK, off = g_rx_off + RX_HDR;
			if (flen > FRAME_MAX + 8u || off + flen > g_rx_len) {
				/* the rest of this burst cannot be trusted */
				g_rx_bad++;
				g_rx_len = g_rx_off = 0;
				return -9;
			}
			g_rx_off = (off + flen + 7u) & ~7u;
			if (flen < 14u + 4u)
				continue;
			*frame = b + off;
			return (int)(flen - 4u);
		}
		g_rx_len = g_rx_off = 0;
		bool cut = false;
		int n = usb_bulk_in_burst(&g_in, &g_tog_in, RX_BUF, 20, &cut);
		if (n <= 0)
			return n;
		if (cut) /* the chip paused for 20 ms inside a burst: its last frame may be cut */
			g_rx_part++;
		g_rx_len = (uint32_t)n;
	}
}
