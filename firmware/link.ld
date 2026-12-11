/*
 * DV4mini application link script (AT32UC3B064).
 *
 * The vendor bootloader owns 0x80000000-0x80003FFF and starts the app at
 * 0x80004000. 0x8000FFF6-0x8000FFFF hold the unit ID and the bootloader
 * request word: the image must end below 0x8000FFF6, or the link fails.
 *
 * Copyright (C) 2026 MW0MWZ
 * SPDX-License-Identifier: GPL-2.0-only
 */
OUTPUT_FORMAT("elf32-avr32", "elf32-avr32", "elf32-avr32")
OUTPUT_ARCH(avr32:uc)
ENTRY(_start)

MEMORY
{
	FLASH (rx)  : ORIGIN = 0x80004000, LENGTH = 49142
	RAM   (rwx) : ORIGIN = 0x00000000, LENGTH = 16K
}

STACK_SIZE = 2K;

SECTIONS
{
	.text :
	{
		KEEP(*(.reset))            /* _start at exactly 0x80004000 */
		. = ALIGN(512);
		_evba = .;
		KEEP(*(.evba))             /* exception table, EVBA-aligned */
		*(.text .text.*)
		*(.rodata .rodata.*)
		. = ALIGN(4);
	} > FLASH

	_sidata = LOADADDR(.data);
	.data : ALIGN(4)
	{
		_sdata = .;
		*(.data .data.*)
		. = ALIGN(4);
		_edata = .;
	} > RAM AT > FLASH

	.bss (NOLOAD) : ALIGN(4)
	{
		_sbss = .;
		*(.bss .bss.*)
		*(COMMON)
		. = ALIGN(4);
		_ebss = .;
	} > RAM

	/* Survives a watchdog reset (if the bootloader leaves it alone). */
	.noinit (NOLOAD) : ALIGN(4)
	{
		*(.noinit .noinit.*)
		. = ALIGN(4);
	} > RAM

	_estack = ORIGIN(RAM) + LENGTH(RAM);
	ASSERT(. + STACK_SIZE <= _estack, "RAM overflow: data + bss + stack exceed 16 KB")

	_image_end = LOADADDR(.data) + SIZEOF(.data);
	ASSERT(_image_end <= 0x8000FFF6, "image reaches the unit ID / bootloader request word")

	/DISCARD/ : { *(.comment) *(.note*) }
}
