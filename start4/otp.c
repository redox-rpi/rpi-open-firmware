/*
 * start4-otp: read-only OTP report for the Pi 400 (rpi-open-firmware #168).
 * Only the read command is ever sent; there is no program/write path in
 * this file.
 *
 * Read sequence for the BCM2711 (command-done is status bit 1 there) from
 * lk-overlay platform/bcm28xx/otp/otp.c (GPLv2+). Row meanings from the
 * Raspberry Pi docs, "OTP register and bit definitions":
 *   17/18 boot mode (18 is a copy), bit 15 "disables ROM RSA key 0
 *   (secure boot enabled if set)"; 47-54 SHA256 of the customer's RSA key.
 * Bit 14 of row 17 ("new signing scheme") is from librerpi rpi-tools
 * signing-tool docs.txt (community notes).
 *
 * The boot signing key rows (19-26) are never printed here: only how many
 * of them are non-zero and whether the copy matches.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include "start4.h"

#define OTP_CONFIG  REG(0x7e20f004)
#define OTP_CTRL_LO REG(0x7e20f008)
#define OTP_CTRL_HI REG(0x7e20f00c)
#define OTP_STATUS  REG(0x7e20f010)
#define OTP_DATA    REG(0x7e20f018)
#define OTP_ADDR    REG(0x7e20f01c)

#define OTP_STAT_CMD_DONE 2u   /* BCM2711 */
#define OTP_CMD_READ      0u
#define OTP_CMD_START     1u

static int otp_wait_done(void) {
	for (int i = 0; i < 1000; i++) {
		delay_us(1);
		if (OTP_STATUS & OTP_STAT_CMD_DONE)
			return 0;
	}
	return -1;
}

/* returns 0 and sets *v, or -1 on a timeout */
int otp_read(uint32_t row, uint32_t *v) {
	int err = 0;
	OTP_CONFIG = 3;
	delay_us(1);
	OTP_CTRL_HI = 0;
	OTP_CTRL_LO = 0;
	OTP_ADDR = 0;
	OTP_DATA = 0;
	OTP_CONFIG = 2;

	OTP_ADDR = row;
	OTP_CTRL_HI = 0;
	OTP_CTRL_LO = OTP_CMD_READ << 1;
	if (otp_wait_done())
		err = -1;
	OTP_CTRL_LO = (OTP_CMD_READ << 1) | OTP_CMD_START;
	if (otp_wait_done())
		err = -1;
	*v = OTP_DATA;

	OTP_CTRL_HI = 0;
	OTP_CTRL_LO = 0;
	OTP_CONFIG = 0;
	return err;
}

static void row(uint32_t r) {
	uint32_t v;
	int e = otp_read(r, &v);
	puts_("OTP ");
	putc_('0' + r / 10);
	putc_('0' + r % 10);
	puts_(" ");
	hex(v);
	puts_(e ? " (timeout)\n" : "\n");
}

void otp_report(void) {
	uint32_t bm, bm2;
	puts_("--- OTP (read only) ---\n");
	row(17);
	row(18);
	otp_read(17, &bm);
	otp_read(18, &bm2);
	kv("bootmode bit 14 (new signing scheme, community notes)", (bm >> 14) & 1);
	kv("bootmode bit 15 (ROM RSA key 0 revoked = secure boot)", (bm >> 15) & 1);
	puts_(bm == bm2 ? "row 18 matches row 17\n" : "row 18 differs from row 17\n");
	for (uint32_t r = 47; r <= 54; r++)
		row(r);   /* customer key hash: all zero if never programmed */

	/* signing key rows: summary only, values never printed */
	uint32_t nz = 0, mism = 0, a, b;
	for (uint32_t i = 0; i < 4; i++) {
		otp_read(19 + i, &a);
		otp_read(23 + i, &b);
		if (a)
			nz++;
		if (b)
			nz++;
		if (a != b)
			mism++;
	}
	kv("signing key rows 19-26 non-zero (values not shown)", nz);
	kv("signing key rows 19-22 vs copy 23-26 mismatches", mism);
	puts_("--- end OTP ---\n");
}
