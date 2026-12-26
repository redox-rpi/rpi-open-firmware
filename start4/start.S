/*
 * start4-hello entry. r0..r5 are left as the bootloader set them and
 * reach hello_main() as its six arguments (VC4 C calling convention), so
 * the first run shows what the bootloader passes.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
.section .text.start, "ax"
.globl _start
_start:
	di
	mov sp, __stack_top
	bl hello_main
1:	b 1b
