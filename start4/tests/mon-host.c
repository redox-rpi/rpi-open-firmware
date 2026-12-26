/* host test of start4/monitor.c: stdin is the serial line, stdout the log */
#include <stdio.h>
#include <stdint.h>
#include "../start4.h"
uint8_t host_ram[0x10000] __attribute__((aligned(4)));
void putc_(char c) { putchar(c); }
void puts_(const char *s) { fputs(s, stdout); }
void hex(uint32_t v) { printf("0x%08x", v); }
void kv(const char *k, uint32_t v) { printf("%s 0x%08x\n", k, v); }
void delay_us(uint32_t us) { (void)us; }
void wdog_feed(void) {}
int uart_getc_timeout(uint32_t us) { (void)us; int c = getchar(); return c == EOF ? -1 : c; }
int otp_read(uint32_t row, uint32_t *v) { *v = 0x1000 + row; return 0; }
void mon_bsta(void) { puts("bsta stub"); }
void mon_regs(void) { puts("regs stub"); }
void mon_led(int on) { printf("led %d\n", on); }
int main(void) { monitor(1); puts("monitor returned"); return 0; }
