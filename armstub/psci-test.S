/*
 * redox-rpi armstub8 PSCI test kernel (rof #161): started by the stub like
 * an arm64 Linux Image (x0 = devicetree, MMU off), at 0x80000 as
 * kernel8.img, in EL2.
 *
 * Core 0 calls the stub's PSCI through SMC the way Linux does and checks
 * each answer: PSCI_VERSION, PSCI_FEATURES for CPU_ON, CPU_ON's errors
 * (core 0 and a started core: ALREADY_ON; MPIDR 4 and 0x100:
 * INVALID_PARAMETERS; entry 0: INVALID_ADDRESS), then starts cores 1-3
 * with CPU_ON (core 3 with the SMC32 ID and junk in the upper halves).
 * Each started core stores the x0 it got (the context_id) and its EL.
 * One line per check, "ok" or "FAIL"; the last line is
 * "psci test: PASS" or "psci test: FAIL, N checks".
 * PL011 at 0x3F201000, already set up (115200 8N1). Position independent.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#define UART		0x3F201000
#define PSCI_VERSION	0x84000000
#define PSCI_FEATURES	0x8400000a
#define CPU_ON32	0x84000003
#define CPU_ON64	0xc4000003
#define AFFINITY_INFO64	0xc4000004
#define CTX		0xc0de0000

	.text
	.globl	_start
_start:
	b	entry			/* arm64 Image header */
	.word	0
	.quad	0			/* text_offset */
	.quad	_end - _start		/* image_size */
	.quad	0x2			/* 4K pages, little endian */
	.quad	0, 0, 0
	.ascii	"ARM\x64"
	.word	0

/* x0 = the call's answer; checked against \want, reported as \name */
.macro	check name, want
	ldr	x16, =\want
	adr	x17, \name
	bl	report
.endm

entry:
	ldr	x19, =UART
	mov	x26, xzr		/* failed checks */
	adr	x0, s_banner
	bl	puts

	ldr	x0, =PSCI_VERSION
	smc	#0
	check	s_version, 0x10000

	ldr	x0, =PSCI_FEATURES
	ldr	x1, =CPU_ON64
	smc	#0
	check	s_feat64, 0

	ldr	x0, =PSCI_FEATURES
	ldr	x1, =CPU_ON32
	smc	#0
	check	s_feat32, 0

	ldr	x0, =PSCI_FEATURES
	ldr	x1, =AFFINITY_INFO64
	smc	#0
	check	s_featno, -1

	ldr	x0, =CPU_ON64		/* core 0 runs this code */
	mov	x1, #0
	adr	x2, secondary
	mov	x3, xzr
	smc	#0
	check	s_on0, -4

	ldr	x0, =CPU_ON64
	mov	x1, #4
	adr	x2, secondary
	smc	#0
	check	s_on4, -2

	ldr	x0, =CPU_ON64
	mov	x1, #0x101
	adr	x2, secondary
	smc	#0
	check	s_onaff1, -2

	ldr	x0, =CPU_ON64
	mov	x1, #1
	mov	x2, xzr
	smc	#0
	check	s_onentry0, -9

	mov	x24, #1			/* core */
start_core:
	ldr	x0, =CPU_ON64
	mov	x1, x24
	cmp	x24, #3
	b.ne	1f
	ldr	x0, =CPU_ON32		/* core 3: SMC32, upper halves junk */
	ldr	x1, =0xffffffff00000003
1:	adr	x2, secondary
	ldr	x3, =CTX
	orr	x3, x3, x24
	cmp	x24, #3
	b.ne	2f
	orr	x3, x3, #0xffffffff00000000
2:	smc	#0
	check	s_on, 0
	adr	x3, flags
	ldr	x25, =50000000		/* about 1 s of polling */
3:	ldr	w4, [x3, x24, lsl #2]
	cbnz	w4, 4f
	subs	x25, x25, #1
	b.ne	3b
4:	mov	x0, x4
	check	s_up, 2			/* the core's EL */
	adr	x3, ctx
	ldr	x0, [x3, x24, lsl #3]
	ldr	x5, =CTX
	orr	x16, x5, x24
	adr	x17, s_ctx
	bl	report
	add	x24, x24, #1
	cmp	x24, #4
	b.ne	start_core

	ldr	x0, =CPU_ON64		/* core 1 is running now */
	mov	x1, #1
	adr	x2, secondary
	smc	#0
	check	s_onagain, -4

	cbnz	x26, 5f
	adr	x0, s_pass
	bl	puts
	b	park
5:	adr	x0, s_fail
	bl	puts
	mov	x0, x26
	bl	puthex
	adr	x0, s_checks
	bl	puts
park:	wfe
	b	park

/* cores 1-3 from CPU_ON: x0 = context_id; no UART, core 0 prints */
secondary:
	mrs	x9, mpidr_el1
	and	x9, x9, #3
	adr	x3, ctx
	str	x0, [x3, x9, lsl #3]
	mrs	x4, CurrentEL
	lsr	x4, x4, #2
	adr	x3, flags
	dmb	sy
	str	w4, [x3, x9, lsl #2]
	dsb	sy
	b	park

/* x0 got, x16 want, x17 name: one line, x26 counts the failures */
report:
	mov	x27, x30
	mov	x28, x0
	adr	x0, s_prefix
	bl	puts
	mov	x0, x17
	bl	puts
	adr	x0, s_got
	bl	puts
	mov	x0, x28
	bl	puthex
	cmp	x28, x16
	b.eq	6f
	add	x26, x26, #1
	adr	x0, s_want
	bl	puts
	mov	x0, x16
	bl	puthex
	adr	x0, s_bad
	bl	puts
	b	7f
6:	adr	x0, s_ok
	bl	puts
7:	mov	x30, x27
	ret

puts:
	mov	x21, x30
	mov	x22, x0
4:	ldrb	w0, [x22], #1
	cbz	w0, 5f
	cmp	w0, #'\n'
	b.ne	6f
	mov	w0, #'\r'
	bl	putc
	mov	w0, #'\n'
6:	bl	putc
	b	4b
5:	mov	x30, x21
	ret

puthex:
	mov	x21, x30
	mov	x22, x0
	mov	w0, #'0'
	bl	putc
	mov	w0, #'x'
	bl	putc
	mov	x23, #60
7:	lsr	x0, x22, x23
	and	x0, x0, #0xF
	cmp	x0, #10
	b.lt	8f
	add	x0, x0, #('A' - 10 - '0')
8:	add	x0, x0, #'0'
	bl	putc
	subs	x23, x23, #4
	b.ge	7b
	mov	x30, x21
	ret

putc:
9:	ldr	w1, [x19, #0x18]	/* FR */
	tbnz	w1, #5, 9b		/* TXFF */
	str	w0, [x19]
	ret

s_banner:   .asciz "\n\npsci test: kernel reached\n"
s_prefix:   .asciz "psci test: "
s_got:	    .asciz ": "
s_want:	    .asciz ", want "
s_ok:	    .asciz " ok\n"
s_bad:	    .asciz " FAIL\n"
s_version:  .asciz "PSCI_VERSION"
s_feat64:   .asciz "PSCI_FEATURES(CPU_ON64)"
s_feat32:   .asciz "PSCI_FEATURES(CPU_ON32)"
s_featno:   .asciz "PSCI_FEATURES(AFFINITY_INFO), not answered"
s_on0:	    .asciz "CPU_ON core 0"
s_on4:	    .asciz "CPU_ON MPIDR 4"
s_onaff1:   .asciz "CPU_ON MPIDR 0x101"
s_onentry0: .asciz "CPU_ON entry 0"
s_on:	    .asciz "CPU_ON next core (1-3, 3 with SMC32)"
s_up:	    .asciz "  core up, its EL"
s_ctx:	    .asciz "  its x0 (context_id)"
s_onagain:  .asciz "CPU_ON core 1 again"
s_pass:	    .asciz "psci test: PASS\n"
s_fail:	    .asciz "psci test: FAIL, "
s_checks:   .asciz " checks\n"
	.balign	4
flags:	.word	0, 0, 0, 0
	.balign	8
ctx:	.quad	0, 0, 0, 0
	.ltorg
_end:
