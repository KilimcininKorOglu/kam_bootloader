OUTPUT_FORMAT("elf64-x86-64")
OUTPUT_ARCH(i386:x86-64)
ENTRY(kam_kernel_main)
SECTIONS
{
    /* test-bios-badaddr links the kernel elsewhere with --defsym. */
    . = DEFINED(KAM_BASE) ? KAM_BASE : 0x100000;
    /* kernel-big.elf has its code after KAM_PAD bytes. */
    .text : { . += DEFINED(KAM_PAD) ? KAM_PAD : 0; *(.text*) }
    .rodata : { *(.rodata*) }
    .data : { *(.data*) }
    .bss : { *(.bss*) *(COMMON*) }
    /DISCARD/ : { *(.eh_frame*) *(.comment*) *(.note*) }
}
