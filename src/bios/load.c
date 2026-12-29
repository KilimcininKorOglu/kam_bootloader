/* KAM BIOS core loader: the part of stage2 below 1MB. It reads the main
 * program from the sectors after stage2 to the top of the free RAM, so that
 * a kernel can have everything below it, checks it and starts it. */

#include "kam/bios_addrs.h"
#include "kam/bios_console.h"
#include "kam/bios_core.h"
#include "kam/blk.h"
#include "kam/memmap.h"

static kam_disk_t kam_disk;
static kam_handoff_t kam_hand;
static kam_u8 kam_first[KAM_SECTOR];

extern kam_u8 kam_bss_start[], kam_bss_end[]; /* linker/bios_load.ld */

static void kam_stop(const char *why) {
    kam_puts(why);
    for (;;)
        kam_cpu_halt();
}

/* CRC-32 of IEEE 802.3, the one of zlib. */
static kam_u32 kam_crc32(const kam_u8 *p, kam_usize n) {
    kam_u32 crc = ~0u;
    int bit;
    for (; n > 0; n--) {
        crc ^= *p++;
        for (bit = 0; bit < 8; bit++)
            crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0);
    }
    return ~crc;
}

static int kam_header_ok(const kam_core_hdr_t *h) {
    static const char magic[] = KAM_CORE_MAGIC;
    kam_usize i;
    for (i = 0; i < sizeof(h->magic); i++) {
        if (h->magic[i] != (kam_u8)magic[i])
            return 0;
    }
    return h->bytes > sizeof(*h) && h->bytes <= KAM_CORE_MAX &&
           h->memory >= h->bytes && h->memory <= KAM_CORE_MAX;
}

/* The sector after stage2. mbr.bin knows where stage2 starts on the drive,
 * and it is still in memory. */
static kam_u64 kam_core_lba(void) {
    const volatile kam_u8 *p =
        (const volatile kam_u8 *)(kam_usize)KAM_MBR_STAGE2_LBA;
    kam_u64 lba = 0;
    int i;
    for (i = 7; i >= 0; i--)
        lba = lba << 8 | p[i];
    return lba * kam_disk.ratio + KAM_STAGE2_SECTORS;
}

static void kam_read(kam_u64 lba, kam_u32 count, kam_u8 *buf) {
    if (kam_disk_read(&kam_disk, lba, count, buf))
        kam_stop("KAM: the main program is unreadable, halting\n");
}

/* stage2.asm calls the first byte, see the linker script. */
__attribute__((section(".text.entry"))) void
kam_load_main(kam_bios_call_fn call, kam_u32 drive) {
    const kam_core_hdr_t *h = (const kam_core_hdr_t *)kam_first;
    kam_u32 sectors;
    kam_u64 lba, base;
    kam_u8 *p;
    for (p = kam_bss_start; p < kam_bss_end; p++)
        *p = 0;

    kam_cons_init();
    if (kam_disk_open(&kam_disk, call, drive))
        kam_stop("KAM: the BIOS cannot read the boot drive, halting\n");
    lba = kam_core_lba();
    kam_read(lba, 1, kam_first);
    if (!kam_header_ok(h))
        kam_stop("KAM: the main program is damaged, halting\n");
    sectors = (h->bytes + KAM_SECTOR - 1) / KAM_SECTOR;
    base = kam_memmap_top((const kam_memmap_t *)KAM_E820_BASE,
                          (kam_u64)h->memory + KAM_SECTOR,
                          KAM_KERNEL_MIN, KAM_MAPPED_END);
    if (base == 0)
        kam_stop("KAM: not enough free RAM, halting\n");
    kam_read(lba, sectors, (kam_u8 *)base);
    if (kam_crc32((const kam_u8 *)base + sizeof(*h), h->bytes - sizeof(*h)) !=
        h->crc)
        kam_stop("KAM: the main program is damaged, halting\n");

    kam_hand.call = call;
    kam_hand.drive = drive;
    kam_hand.config_volume = (const char *)KAM_CONFIG_VOLUME;
    kam_hand.config_keyboard = (const char *)KAM_CONFIG_KEYBOARD;
    kam_hand.base = base;
    ((kam_core_fn)(base + sizeof(*h)))(&kam_hand);
}
