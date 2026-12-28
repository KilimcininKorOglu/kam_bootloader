OUTPUT_FORMAT("elf64-x86-64")
OUTPUT_ARCH(i386:x86-64)
ENTRY(kam_bios_main)
SECTIONS
{
    /* Position independent, linked at 0: src/bios/load.c puts it where the
     * RAM is, kam_bios_main applies the relocations. */
    . = 0;
    kam_core_base = .;
    /* kam_core_hdr_t */
    .header : {
        LONG(0x434D414B) LONG(0x3145524F)  /* "KAMCORE1" */
        LONG(kam_bss_start) LONG(kam_bss_end)
        QUAD(0) QUAD(0)
    }
    /* load.c calls the first byte: kam_bios_main has its own section. */
    .text : { *(.text.entry) *(.text*) }
    /* test-bios-core makes the program bigger with --defsym. */
    .rodata : { . += DEFINED(KAM_PAD) ? KAM_PAD : 0; *(.rodata*) }
    .data : { *(.data*) }
    .rela.dyn : {
        kam_rela_start = .;
        *(.rela*)
        kam_rela_end = .;
    }
    .dynamic : { *(.dynamic) }
    .dynsym : { *(.dynsym) }
    .dynstr : { *(.dynstr) }
    .gnu.hash : { *(.gnu.hash) }
    .hash : { *(.hash) }

    /* Not in the file. kam_bios_main clears it. */
    .bss (NOLOAD) : ALIGN(16) {
        kam_bss_start = .;
        *(.bss*) *(COMMON*)
        kam_bss_end = .;
    }
    /DISCARD/ : { *(.eh_frame*) *(.comment*) *(.note*) }
}
