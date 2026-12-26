/* monitor payloads: loaded at 0xC1000000 (uncached SDRAM), entry first */
ENTRY(blink)
SECTIONS
{
	. = 0xC1000000;
	.text : { KEEP(*(.text.start)) *(.text .text.*) *(.rodata .rodata.*) *(.data .data.*) *(.bss .bss.* COMMON) }
	/DISCARD/ : { *(.comment) *(.note*) }
}
