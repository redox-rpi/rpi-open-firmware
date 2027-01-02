/*
 * rtl8152-host.c: rtl8152.c's receive path on the host (rof #118): bursts
 * of several frames with 24-byte headers on 8-byte boundaries, runts, a
 * bad length, an empty read, and frames that end exactly at the burst's
 * end. Run: bootcode/tests/rtl8152-test.sh.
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
bool usb_bulk_endpoints(const struct usb_dev *d, struct usb_ep *in, struct usb_ep *out) {
	(void)d, (void)in, (void)out;
	return false;
}

static uint8_t dma[32768];
static uint8_t bursts[8][32768];
static int burst_len[8], nbursts, next_burst;
const uint8_t *usb_dma_in(void) { return dma; }
int usb_bulk_in_burst(const struct usb_ep *ep, uint32_t *t, uint32_t len, uint32_t ms, bool *cut) {
	(void)ep, (void)t, (void)len, (void)ms;
	*cut = false;
	if (next_burst >= nbursts)
		return 0;
	memcpy(dma, bursts[next_burst], (size_t)burst_len[next_burst]);
	return burst_len[next_burst++];
}
#include "../rtl8152.c"

/* append a frame of n bytes (CRC included) with fill byte c to burst b */
static void add(int b, uint32_t n, uint8_t c) {
	uint8_t *p = bursts[b] + burst_len[b];
	memset(p, 0, 24);
	p[0] = (uint8_t)n, p[1] = (uint8_t)(n >> 8);
	memset(p + 24, c, n);
	burst_len[b] = (int)((burst_len[b] + 24 + (int)n + 7) & ~7);
}

static int fails;
static void expect(int want_len, uint8_t c) {
	const uint8_t *f = 0;
	int n = rtl8152_recv_ref(&f);
	bool ok = n == want_len && (n <= 0 || (f[0] == c && f[n - 1] == c));
	printf("%s  want %d got %d\n", ok ? "ok  " : "FAIL", want_len, n);
	if (!ok)
		fails++;
}

int main(void) {
	/* burst 0: three frames, one odd length so the next starts on 8 */
	add(0, 64, 0x11);
	add(0, 1518, 0x22);
	add(0, 67, 0x33);
	/* burst 1: a runt (skipped), then a frame */
	add(1, 10, 0x44);
	add(1, 100, 0x55);
	/* burst 2: a frame, then a header with a length past the end */
	add(2, 200, 0x66);
	bursts[2][burst_len[2]] = 0xff, bursts[2][burst_len[2] + 1] = 0x0f;
	burst_len[2] += 24;
	/* burst 3: one full-size frame that ends exactly at the end */
	add(3, 1518, 0x77);
	burst_len[3] = 24 + 1518;
	nbursts = 4;
	g_in.mps = 512;
	expect(60, 0x11);
	expect(1514, 0x22);
	expect(63, 0x33);
	expect(96, 0x55);
	expect(196, 0x66);
	expect(-9, 0);
	expect(1514, 0x77);
	expect(0, 0);
	printf(fails ? "rtl8152-test: %d failed\n" : "rtl8152-test: all ok\n", fails);
	return fails != 0;
}
