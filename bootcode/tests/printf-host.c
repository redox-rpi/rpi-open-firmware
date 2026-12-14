/*
 * Host test for printf.c (rof #86): the quiet release console and the
 * time stamps of the boot log. Built with BOOT=1 by printf-test.sh.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "hw.h"
#include <stdio.h>
#include <string.h>

uint32_t g_now_us;
static char g_uart[4096];
static unsigned g_uart_n;

void uart_putc(char c) {
	if (g_uart_n < sizeof g_uart - 1)
		g_uart[g_uart_n++] = c;
}

static int fails;

static void expect(const char *name, const char *want) {
	g_uart[g_uart_n] = 0;
	if (strcmp(g_uart, want)) {
		fprintf(stdout, "FAIL %s:\n  got  [%s]\n  want [%s]\n", name, g_uart, want);
		fails++;
	} else {
		fprintf(stdout, "ok   %s\n", name);
	}
	g_uart_n = 0;
}

int main(void) {
	/* verbose boot: buffered lines keep the time they were printed at */
	con_buffer();
	g_now_us = 12345;
	fw_printf("\n\nredox-rpi bootcode test\n");
	g_now_us = 250000;
	fw_printf("part one, ");
	g_now_us = 260000;
	fw_printf("part two %u\n", 7u);
	expect("buffered, nothing out yet", "");
	g_now_us = 3374000;
	con_config(true);
	expect("uart_2ndstage=1 sends the stamped buffer",
	       "\n\n[    12 ms] redox-rpi bootcode test\n[   250 ms] part one, part two 7\n");
	fw_printf("boot64: kernel loaded\r\n");
	expect("a later line, CR LF", "[  3374 ms] boot64: kernel loaded\r\n");
	g_now_us = 1234567890;
	fw_printf("x\n");
	expect("wide time", "[1234567 ms] x\n");

	/* quiet boot: only err lines, stamped */
	con_buffer();
	g_now_us = 5000;
	fw_printf("sdram: ready\n");
	con_config(false);
	expect("quiet: buffer dropped", "");
	g_now_us = 7000;
	fw_printf("arm: clock 1000 MHz\n");
	expect("quiet: info line dropped", "");
	fw_printf("err boot64: not found\n");
	expect("quiet: err line, stamped", "[     7 ms] err boot64: not found\n");

	/* an err line before config.txt sends the buffer and keeps it on */
	con_buffer();
	g_now_us = 1000;
	fw_printf("banner\n");
	g_now_us = 2000;
	fw_printf("err sd: no card\n");
	expect("early err sends the buffer", "[     1 ms] banner\n[     2 ms] err sd: no card\n");
	fw_printf("next\n");
	expect("and keeps the console on", "[     2 ms] next\n");

	printf(fails ? "%d failed\n" : "all ok\n", fails);
	return fails != 0;
}
