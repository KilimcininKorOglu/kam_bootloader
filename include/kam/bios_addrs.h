#ifndef KAM_BIOS_ADDRS_H
#define KAM_BIOS_ADDRS_H

/* Fixed physical addresses of the BIOS boot path, all below 1MB:
 *
 *   0x00600  disk packets for int 13h (KAM_DAP_BASE)
 *   0x05000  memory map, filled by stage2.asm
 *   0x07000  16-bit stack top
 *   0x08000  stage2.asm (2KB), then the C payload at 0x8800
 *   0x10000  page tables, 3 pages
 *   0x20000  disk buffer for int 13h
 *   0x30000  variables of the C payload (linker/bios_payload.ld)
 *   0x90000  64-bit stack top
 *
 * mbr.asm, stage2.asm and the linker script use the same numbers. */

#define KAM_DAP_BASE      0x600u
#define KAM_E820_BASE     0x5000u
#define KAM_DISK_BUF      0x20000u
#define KAM_DISK_BUF_SECTORS 64u      /* 512-byte sectors */
#define KAM_KERNEL_MIN    0x100000u   /* kernels stay clear of this loader */
#define KAM_MAPPED_END    0x40000000u /* stage2.asm identity-maps 0..1GB */

#endif
