/* KAM BIOS stage2 C payload. Runs in 64-bit long mode, entered from
 * stage2.asm. Freestanding, BSS-free by construction (fixed-address
 * concat has no loader to zero BSS, so all state is stack or assigned). */

#include "kam/types.h"
#include "kam/memmap.h"
#include "kam/bios_addrs.h"
#include "kam/bios_console.h"
#include "kam/elf.h"

static void kam_print_e820(const kam_memmap_t *map) {
    kam_u64 free_bytes = 0;
    kam_u32 i;
    for (i = 0; i < map->count; i++) {
        if (map->entries[i].type == KAM_MEM_FREE)
            free_bytes += map->entries[i].len;
    }
    kam_puts("E820 entries: ");
    kam_put_u64(map->count);
    kam_puts("\nFree RAM: ");
    kam_put_u64(free_bytes);
    kam_puts(" bytes\n");
}

/* Segments must stay clear of this loader and the staged file (all below
 * 1MB), inside the identity-mapped range, and in RAM the BIOS calls free.
 * Nothing else owns memory here, so nobody would report a conflict. */
static int kam_segments_ok(const kam_memmap_t *map, const kam_seg_t *segs,
                           kam_usize n) {
    kam_usize i;
    for (i = 0; i < n; i++) {
        if (segs[i].paddr < KAM_KERNEL_MIN ||
            segs[i].paddr + segs[i].memsz > KAM_MAPPED_END ||
            !kam_memmap_holds(map, segs[i].paddr, segs[i].memsz,
                              KAM_MEM_FREE))
            return 0;
    }
    return 1;
}

void kam_bios_main(void) {
    const kam_memmap_t *map = (const kam_memmap_t *)KAM_E820_BASE;
    const kam_u8 *kfile = (const kam_u8 *)KAM_KFILE_BASE;
    kam_seg_t segs[KAM_ELF_MAXSEG];
    kam_usize nseg = 0;
    kam_u64 entry;

    kam_cons_init();
    kam_puts("KAM BIOS stage2\n");
    kam_print_e820(map);

    /* The MBR staged KERNEL.ELF as raw file bytes; parse + load it. */
    entry = kam_elf_prepare(kfile, KAM_KFILE_MAX, segs, &nseg);
    if (entry == 0) {
        kam_puts("KAM: bad kernel ELF\n");
        return;
    }
    kam_puts("KAM: kernel segs: ");
    kam_put_u64(nseg);
    kam_puts("\nKAM: entry ");
    kam_put_hex(entry);
    kam_puts(" seg0 ");
    kam_put_hex(segs[0].paddr);
    kam_putc('\n');
    if (!kam_segments_ok(map, segs, nseg)) {
        kam_puts("KAM: kernel does not fit in free RAM\n");
        return;
    }
    kam_elf_commit(kfile, segs, nseg);
    kam_puts("KAM: jumping to kernel.\n");
    ((kam_kernel_fn)entry)(map);
    kam_puts("KAM: kernel returned, halting.\n");
}
