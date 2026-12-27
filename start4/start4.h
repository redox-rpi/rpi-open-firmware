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
/* monitor build (MONITOR=1) */
void mon_bsta(void);
void mon_regs(void);
void mon_led(int on);
void monitor(uint32_t wait_s);
int mon_run(int argc, char **argv);
int parse_hex(const char *s, uint32_t *out);
int split(char *s, char **argv, int max);
uint32_t crc32_buf(uint32_t a, uint32_t n);
void hex8_(uint32_t v);
void wdog_set(uint32_t s);          /* 0 = off, else seconds (max 16) */
extern uint32_t entry_regs[6];
void cmd_elf(uint32_t b, uint32_t len);
void cmd_boot(uint32_t b, uint32_t len, uint32_t wdog_s);
#endif
