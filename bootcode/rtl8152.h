/*
 * rtl8152.h: the Realtek RTL8152 USB Ethernet chip of the Zero 2 W
 * Ethernet/USB hub HATs, for network boot (rof #118 N3).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef RTL8152_H
#define RTL8152_H
#include "usb.h"
#include <stdbool.h>
#include <stdint.h>

#define RTL8152_VID 0x0bdau
#define RTL8152_PID 0x8152u

bool rtl8152_start(const struct usb_dev *dev, uint32_t link_ms);
const uint8_t *rtl8152_mac(void);
void rtl8152_stop(void);
int rtl8152_send(const void *frame, uint32_t len);
int rtl8152_recv_ref(const uint8_t **frame);
/* the chip version (4C00, 4C10) and the link line for the boot screen */
uint32_t rtl8152_version(void);
const char *rtl8152_link(void);

#endif
