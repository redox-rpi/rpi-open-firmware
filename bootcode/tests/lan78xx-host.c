/*
 * lan78xx-host.c: lan78xx.c's burst receive path on the host (rof #120):
 * bursts of several frames, each after a 10-byte header and padded so that
 * the next header starts on a 4-byte boundary, a frame with the receive
 * error bit, a bad length, an empty read, and a frame that ends exactly at
 * the burst's end. Run: bootcode/tests/lan78xx-test.sh.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#include "../hw.h"
#include "../usb.h"
static uint32_t fake_us;
static uint32_t fake_timer_us(void) { return fake_us += 3; }
#define timer_us fake_timer_us
uint32_t board_serial(void) { return 0x12345678u; }
void udelay(uint32_t us) { fake_us += us; }
int usb_control(const struct usb_ep *ep0, const struct usb_setup *s, void *data) {
	(void)ep0, (void)s, (void)data;
	return -1;
}
int usb_bulk(const struct usb_ep *ep, bool in, uint32_t *t, void *buf, uint32_t len) {
	(void)ep, (void)in, (void)t, (void)buf;
	return (int)len;
}
int usb_bulk_in_try(const struct usb_ep *ep, uint32_t *t, void *buf, uint32_t len) {
	(void)ep, (void)t, (void)buf, (void)len;
	return 0;
}
bool usb_bulk_endpoints(const struct usb_dev *d, struct usb_ep *in, struct usb_ep *out) {
	(void)d, (void)in, (void)out;
	return false;
}
void usb_stats(uint32_t *x, uint32_t *o) { *x = *o = 0; }
bool usb_probe_root(void) { return false; }
const struct usb_dev *usb_find(uint16_t vid, uint16_t pid) {
	(void)vid, (void)pid;
	return 0;
}

static uint8_t dma[0x20000];
static uint8_t bursts[8][16384];
static int burst_len[8], nbursts, next_burst;
static uint32_t asked;
const uint8_t *usb_dma_in(void) { return dma; }
int usb_bulk_in_burst(const struct usb_ep *ep, uint32_t *t, uint32_t len, uint32_t ms, bool *cut) {
	(void)ep, (void)t, (void)ms;
	asked = len;
	*cut = false;
	if (next_burst >= nbursts)
		return 0;
	memcpy(dma, bursts[next_burst], (size_t)burst_len[next_burst]);
	return burst_len[next_burst++];
}
#include "../lan78xx.c"

/* append a frame of n bytes with fill byte c to burst b; a are extra rx_cmd_a bits */
static void add(int b, uint32_t n, uint8_t c, uint32_t a) {
	uint8_t *p = bursts[b] + burst_len[b];
	uint32_t w = (n & 0x3fffu) | a;
	memset(p, 0, 10);
	p[0] = (uint8_t)w, p[1] = (uint8_t)(w >> 8), p[2] = (uint8_t)(w >> 16), p[3] = (uint8_t)(w >> 24);
	memset(p + 10, c, n);
	/* Linux lan78xx_rx: align_count = (4 - ((size + RXW_PADDING) % 4)) % 4 */
	burst_len[b] += 10 + (int)n + (int)((4u - ((n + 2u) % 4u)) % 4u);
}

static int fails;
static void expect(int want_len, uint8_t c) {
	const uint8_t *f = 0;
	int n = lan78xx_recv_ref(&f);
	bool ok = n == want_len && (n <= 0 || (f[0] == c && f[n - 1] == c && f >= dma + 10 &&
	                                       ((uintptr_t)(f - dma) - 10u) % 4u == 0));
	printf("%s  want %d got %d\n", ok ? "ok  " : "FAIL", want_len, n);
	if (!ok)
		fails++;
}

int main(void) {
	/* burst 0: four frames of each length mod 4, so every padding case comes up */
	add(0, 64, 0x11, 0);
	add(0, 1514, 0x22, 0);
	add(0, 61, 0x33, 0);
	add(0, 63, 0x34, 0);
	/* burst 1: a frame with the receive error bit (skipped with -10), then a frame */
	add(1, 100, 0x44, RX_CMD_A_RXE);
	add(1, 98, 0x55, 0);
	/* burst 2: a frame, then a header with a length past the end */
	add(2, 200, 0x66, 0);
	bursts[2][burst_len[2]] = 0xff, bursts[2][burst_len[2] + 1] = 0x05;
	burst_len[2] += 10;
	/* burst 3: one full-size frame that ends exactly at the end */
	add(3, 1518, 0x77, 0);
	burst_len[3] = 10 + 1518;
	nbursts = 4;
	g_in.mps = 512;
	expect(64, 0x11);
	expect(1514, 0x22);
	expect(61, 0x33);
	expect(63, 0x34);
	expect(-10, 0);
	expect(98, 0x55);
	expect(200, 0x66);
	expect(-9, 0);
	expect(1518, 0x77);
	expect(0, 0);
	if (asked != RX_READ || RX_READ % 512u || RX_READ < RX_BURST + 2048u) {
		printf("FAIL  read of %u bytes, want %u (a multiple of 512, above the cap)\n", asked, RX_READ);
		fails++;
	}
	lan78xx_rx_stats();
	printf(fails ? "lan78xx-test: %d failed\n" : "lan78xx-test: all ok\n", fails);
	return fails != 0;
}
