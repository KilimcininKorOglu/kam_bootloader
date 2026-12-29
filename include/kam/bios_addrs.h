#ifndef KAM_BIOS_ADDRS_H
#define KAM_BIOS_ADDRS_H

/* Fixed physical addresses of the BIOS boot path, all below 1MB:
 *
 *   0x00600  disk packets for int 13h (KAM_DAP_BASE)
 *   0x05000  memory map, filled by stage2.asm
 *   0x07000  16-bit stack top
 *   0x07C00  mbr.asm, with the place of stage2 on the drive
 *   0x08000  stage2.asm (2KB), then the core loader at 0x8800, up to 0xC000
 *   0x20000  disk buffer for int 13h
 *   0x28000  variables of the core loader (linker/bios_load.ld), later the
 *            boot parameters and the command line of a Linux kernel
 *   0x30000  page tables, 66 pages
 *   0x90000  64-bit stack top
 *
 * The main program is at the top of the free RAM. mbr.asm, stage2.asm and
 * the linker script use the same numbers. */

#define KAM_DAP_BASE       0x600u
#define KAM_E820_BASE      0x5000u
#define KAM_MBR_STAGE2_LBA 0x7DB0u     /* u64, offset 432 of the MBR */
#define KAM_CONFIG_KEYBOARD 0x87B0u    /* text, before the next one */
#define KAM_CONFIG_VOLUME  0x87C0u     /* text, the end of stage2.asm */
#define KAM_STAGE2_SECTORS 32u         /* the main program follows */
#define KAM_DISK_BUF       0x20000u
#define KAM_DISK_BUF_SECTORS 64u       /* 512-byte sectors */
#define KAM_LINUX_PARAMS   0x28000u    /* 4KB */
#define KAM_LINUX_CMDLINE  0x29000u    /* 4KB, KAM_CMDLINE_CHARS */
#define KAM_KERNEL_MIN     0x100000u  /* kernels stay clear of the loader */
#define KAM_MAPPED_END     0x1000000000ull /* stage2.asm maps 0..64GB */

#endif
