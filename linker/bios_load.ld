OUTPUT_FORMAT("elf64-x86-64")
OUTPUT_ARCH(i386:x86-64)
ENTRY(kam_load_main)
SECTIONS
{
    /* stage2.asm calls the first byte: kam_load_main has its own section. */
    . = 0x8800;
    .text : { *(.text.entry) *(.text*) }
    .rodata : { *(.rodata*) }
    .data : { *(.data*) }
    ASSERT(. <= 0xC000, "the BIOS loader is too big: stage2 is 16KB")

    /* Not in the file. kam_load_main clears it. */
    . = 0x28000;
    .bss (NOLOAD) : {
        kam_bss_start = .;
        *(.bss*) *(COMMON*)
        kam_bss_end = .;
    }
    ASSERT(. <= 0x30000, "the BIOS loader has too many variables")
    /DISCARD/ : { *(.eh_frame*) *(.comment*) *(.note*) }
}
