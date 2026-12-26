/* start4-hello / start4-otp: shared helpers (hello.c). SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef START4_H
#define START4_H
#include <stdint.h>
#define REG(a) (*(volatile uint32_t *)(a))
void delay_us(uint32_t us);
void putc_(char c);
void puts_(const char *s);
void hex(uint32_t v);
void kv(const char *k, uint32_t v);
int uart_getc_timeout(uint32_t us);
void wdog_feed(void);
int otp_read(uint32_t row, uint32_t *v);
void otp_report(void);
void otp_key_mode(void);   /* only in the local build (otp-key.c, never in a repo) */
#endif
