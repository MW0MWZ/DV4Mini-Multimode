/*
 * Start-up and exception table for the DV4mini application.
 *
 * The vendor bootloader jumps to 0x80004000 (_start). Interrupts are
 * masked, the stack and EVBA are set, .data is copied, .bss is cleared
 * and main() is called.
 *
 * Exceptions: every entry loads its offset into r12 and jumps to a common
 * entry, which passes the stacked status register and return address to
 * fault_handler() (it never returns: it resets the chip).
 *
 * Interrupts: the INTC autovector of each group points at a stub here.
 * For INT0-3 the CPU itself saves r8-r12, lr, sr and pc, so a stub only
 * calls the C handler (which keeps r0-r7 as the ABI requires) and returns
 * with rete. EVBA is 512-byte aligned and every offset is below 0x200, so
 * EVBA | offset (what the CPU computes) equals EVBA + offset.
 *
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * Copyright (C) 2026 MW0MWZ
 * SPDX-License-Identifier: GPL-2.0-only
 */
	.section .reset, "ax", @progbits
	.global	_start
	.type	_start, @function
_start:
	ssrf	16			/* GM: mask all interrupts */
	lddpc	sp, .Lestack
	lddpc	r0, .Levba
	mtsr	4, r0			/* EVBA (system register address 4) */
	csrf	21			/* EM: exceptions may now be taken */

	lddpc	r0, .Lsidata		/* copy .data from flash */
	lddpc	r1, .Lsdata
	lddpc	r2, .Ledata
1:	cp.w	r1, r2
	brhs	2f
	ld.w	r3, r0++
	st.w	r1++, r3
	rjmp	1b

2:	lddpc	r1, .Lsbss		/* clear .bss */
	lddpc	r2, .Lebss
	mov	r3, 0
3:	cp.w	r1, r2
	brhs	4f
	st.w	r1++, r3
	rjmp	3b

4:	lddpc	r0, .Lmain
	icall	r0
5:	rjmp	5b

	.balign	4
.Lestack:	.long	_estack
.Levba:		.long	_evba
.Lsidata:	.long	_sidata
.Lsdata:	.long	_sdata
.Ledata:	.long	_edata
.Lsbss:		.long	_sbss
.Lebss:		.long	_ebss
.Lmain:		.long	main

/* ------------------------------------------------------------------ */

	.section .evba, "ax", @progbits
	.balign	512
	.global	_evba_table
_evba_table:

	.macro	EXC offset
	.org	\offset
	mov	r12, \offset
	rjmp	.Lfault
	.endm

	EXC	0x000			/* unrecoverable exception */
	EXC	0x004			/* TLB multiple hit */
	EXC	0x008			/* bus error, data fetch */
	EXC	0x00C			/* bus error, instruction fetch */
	EXC	0x010			/* NMI */
	EXC	0x014			/* instruction address */
	EXC	0x018			/* ITLB protection */
	EXC	0x01C			/* breakpoint */
	EXC	0x020			/* illegal opcode */
	EXC	0x024			/* unimplemented instruction */
	EXC	0x028			/* privilege violation */
	EXC	0x02C			/* floating point */
	EXC	0x030			/* coprocessor absent */
	EXC	0x034			/* data address, read */
	EXC	0x038			/* data address, write */
	EXC	0x03C			/* DTLB protection, read */
	EXC	0x040			/* DTLB protection, write */
	EXC	0x044			/* DTLB modified */
	EXC	0x050			/* ITLB miss */
	EXC	0x060			/* DTLB miss, read */
	EXC	0x070			/* DTLB miss, write */

	.org	0x100			/* supervisor call: not used */
	mov	r12, -1			/* marks scall (0x100 does not fit) */
	rjmp	.Lfault

	/* Interrupt stubs (autovector targets). */
	.balign	4
	.global	_irq_usb
_irq_usb:
	rcall	usb_isr
	rete

	.balign	4
	.global	_irq_spi0
_irq_spi0:
	rcall	spi0_isr
	rete

	/* Common exception entry: r12 = offset; the CPU pushed SR then PC. */
.Lfault:
	ld.w	r11, sp[0]		/* stacked status register */
	ld.w	r10, sp[4]		/* stacked return address */
	lddpc	r9, .Lfault_handler
	icall	r9
6:	rjmp	6b

	.balign	4
.Lfault_handler:	.long	fault_handler
