/* KAM test kernel. Loaded by both the BIOS and UEFI paths as an ELF64
 * image linked at 1MB; entered as kam_kernel_main(map) in 64-bit mode.
 * Uses only the bare-metal serial (no firmware on either path).
 * Prints KAM-KERNEL-OK only when the map it got is usable. */

#include "kam/types.h"
#include "kam/memmap.h"
#include "kam/raw_serial.h"

/* The QEMU test machines have 128MB; every firmware leaves half free. */
#define KAM_TEST_MIN_FREE (64u << 20)

static kam_u64 kam_free_bytes(const kam_memmap_t *map) {
    kam_u64 sum = 0;
    kam_u32 i;
    for (i = 0; i < map->count; i++) {
        if (map->entries[i].type == KAM_MEM_FREE)
            sum += map->entries[i].len;
    }
    return sum;
}

void kam_kernel_main(const kam_memmap_t *map) {
    kam_u64 free_bytes;

    kam_raw_serial_init();
    kam_raw_puts("KAM-KERNEL\n");
    kam_raw_puts("Kernel sees entries: ");
    kam_raw_put_u64(map->count);
    kam_raw_puts("\n");
    if (map->count == 0 || map->count > KAM_MEMMAP_MAX) {
        kam_raw_puts("KAM-KERNEL bad map, halting.\n");
        kam_raw_halt();
    }
    free_bytes = kam_free_bytes(map);
    kam_raw_puts("Kernel free RAM: ");
    kam_raw_put_u64(free_bytes);
    kam_raw_puts(" bytes\n");
    if (free_bytes >= KAM_TEST_MIN_FREE)
        kam_raw_puts("KAM-KERNEL-OK\n");
    kam_raw_puts("KAM-KERNEL halting.\n");
    kam_raw_halt();
}
