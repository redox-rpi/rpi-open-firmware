/*
 * start4-hello: runs as start4.elf on the Pi 4 / Pi 400 (BCM2711), loaded
 * by the official EEPROM bootloader into SDRAM (already set up).
 * Load rules (librerpi rpi-open-firmware docs/start4.txt, community notes):
 * every LOAD segment above 32 MB, at most 12 MB, entry = ELF entry.
 * We link at 0xC4000000 (uncached alias, +64 MB), as lk-overlay does.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
ENTRY(_start)

MEMORY
{
	ram (rwx) : ORIGIN = 0xC4000000, LENGTH = 0x100000
}

SECTIONS
{
	.text : {
		KEEP(*(.text.start))
		*(.text .text.*)
	} > ram

	/* the bootloader looks for these two by name */
	.text.firmware_rev : ALIGN(16) { KEEP(*(.firmware_rev)) } > ram
	.text.bootloader_state : ALIGN(16) { KEEP(*(.bootloader_state)) } > ram

	.rodata : { *(.rodata .rodata.*) } > ram
	.data : { *(.data .data.*) } > ram

	.bss (NOLOAD) : {
		. = ALIGN(4);
		__start_bss = .;
		*(.bss .bss.* COMMON)
		. = ALIGN(4);
		__stop_bss = .;
	} > ram

	__stack_top = ORIGIN(ram) + LENGTH(ram);

	/DISCARD/ : { *(.comment) *(.note*) }
}
