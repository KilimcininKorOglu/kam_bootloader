/* The C part of the BIOS Linux fixture: flat, runs at any address. */
OUTPUT_FORMAT("elf64-x86-64")
OUTPUT_ARCH(i386:x86-64)
ENTRY(kam_bz_main)
SECTIONS
{
    . = 0;
    .text : { *(.text.entry) *(.text*) *(.rodata*) }
    .data : { *(.data*) *(.got*) *(.bss*) *(COMMON*) }
    ASSERT(SIZEOF(.data) == 0, "the fixture must not have variables")
    /DISCARD/ : { *(.eh_frame*) *(.comment*) *(.note*) }
}
