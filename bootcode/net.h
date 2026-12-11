/*
 * net.h: ARP, IPv4, UDP, DHCP and TFTP for network boot (rof #119, #120).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef NET_H
#define NET_H
#include <stdbool.h>
#include <stdint.h>

bool net_dhcp(void);
int net_tftp(uint32_t server, uint32_t port, const char *file, uint8_t *dst, uint32_t max, uint32_t blksize,
             uint32_t window);
uint32_t net_parse_ip(const char *s, bool *ok);
uint32_t net_boot_server(void);
void net_set_link(uint32_t flags);
void net_stop(void);
/* net_tftp returns the size, -2 when the server has no such file, -1 on other errors */
/* called by net_tftp after each block when set and the server sent tsize (bytes done, file size) */
extern void (*g_tftp_progress)(uint32_t done, uint32_t total);
void net_print_ip(uint32_t ip);

#endif
