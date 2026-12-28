OUTPUT_FORMAT("elf64-x86-64")
OUTPUT_ARCH(i386:x86-64)
ENTRY(kam_bios_main)
SECTIONS
{
    /* stage2.asm calls the first byte: kam_bios_main has its own section. */
    . = 0x8800;
    .text : { *(.text.entry) *(.text*) }
    .rodata : { *(.rodata*) }
    .data : { *(.data*) }
    /* Page tables start at 0x10000. */
    ASSERT(. <= 0xF800, "BIOS payload is too big: stage2 is 60 sectors")

    /* Not in the file. kam_bios_main clears it. */
    . = 0x30000;
    .bss (NOLOAD) : {
        kam_bss_start = .;
        *(.bss*) *(COMMON*)
        kam_bss_end = .;
    }
    ASSERT(. <= 0x80000, "BIOS variables reach the 64-bit stack")
    /DISCARD/ : { *(.eh_frame*) *(.comment*) *(.note*) }
}
