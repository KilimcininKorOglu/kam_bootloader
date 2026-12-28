#ifndef KAM_MEMMAP_H
#define KAM_MEMMAP_H

/* Shared memory-map format. Shaped like a BIOS E820 entry so the BIOS
 * path can store firmware entries verbatim; the UEFI path converts
 * EFI_MEMORY_DESCRIPTORs into the same shape.
 *
 * Only type 1 (usable RAM) is portable across paths. Any other value
 * is the raw firmware type of that path (E820 on BIOS, EFI_MEMORY_TYPE
 * on UEFI) and must not be compared across paths. */

#include "types.h"

#define KAM_MEM_FREE 1u

typedef struct kam_mementry {
    kam_u64 base;
    kam_u64 len;
    kam_u32 type;   /* KAM_MEM_FREE or the raw firmware type */
    kam_u32 flags;  /* E820 extended attributes / ACPI bits */
} kam_mementry_t;

#define KAM_MEMMAP_MAX 64

typedef struct kam_memmap {
    kam_u32 count;
    kam_u32 _pad;
    kam_mementry_t entries[KAM_MEMMAP_MAX];
} kam_memmap_t;

KAM_STATIC_ASSERT(sizeof(kam_mementry_t) == 24, mementry_size);

/* Kernel entry: the map pointer is the first argument of the System V
 * calling convention on both paths. The UEFI build targets Windows, whose
 * x86_64 convention passes it in another register. */
#if defined(__x86_64__) && defined(__GNUC__) || defined(__clang__) && defined(_M_X64)
#define KAM_KERNEL_ABI __attribute__((sysv_abi))
#elif defined(_M_X64)
#error "KAM: MSVC cannot call the System V kernel entry, use clang-cl"
#else
#define KAM_KERNEL_ABI
#endif

typedef void(KAM_KERNEL_ABI *kam_kernel_fn)(const kam_memmap_t *map);

/* Add a range. Ranges that touch and share type and flags become one
 * entry. Returns 0 when the map has no room left. */
static inline int kam_memmap_add(kam_memmap_t *map, kam_u64 base, kam_u64 len,
                                 kam_u32 type, kam_u32 flags) {
    kam_mementry_t *e = map->entries;
    kam_u32 i;
    for (i = 0; i < map->count; i++, e++) {
        if (e->type != type || e->flags != flags)
            continue;
        if (e->base + e->len == base) {
            e->len += len;
            return 1;
        }
        if (base + len == e->base) {
            e->base = base;
            e->len += len;
            return 1;
        }
    }
    if (map->count >= KAM_MEMMAP_MAX)
        return 0;
    e->base = base;
    e->len = len;
    e->type = type;
    e->flags = flags;
    map->count++;
    return 1;
}

/* One entry of the given type holds all of [base, base + len). */
static inline int kam_memmap_holds(const kam_memmap_t *map, kam_u64 base,
                                   kam_u64 len, kam_u32 type) {
    kam_u32 i;
    for (i = 0; i < map->count; i++) {
        const kam_mementry_t *e = &map->entries[i];
        if (e->type == type && base >= e->base && len <= e->len &&
            base - e->base <= e->len - len)
            return 1;
    }
    return 0;
}

/* Lowest multiple of align (a power of two) where len bytes of free RAM lie
 * between start and end. 0 = there is no such place. */
static inline kam_u64 kam_memmap_low(const kam_memmap_t *map, kam_u64 len,
                                     kam_u64 align, kam_u64 start,
                                     kam_u64 end) {
    kam_u64 best = 0;
    kam_u32 i;
    for (i = 0; i < map->count; i++) {
        const kam_mementry_t *e = &map->entries[i];
        kam_u64 lo = e->base > start ? e->base : start;
        kam_u64 hi = e->base + e->len < end ? e->base + e->len : end;
        lo = (lo + align - 1) & ~(align - 1);
        if (e->type == KAM_MEM_FREE && lo <= hi && hi - lo >= len &&
            (best == 0 || lo < best))
            best = lo;
    }
    return best;
}

/* Highest page-aligned address where len bytes of free RAM lie between
 * start and end. 0 = there is no such place. */
static inline kam_u64 kam_memmap_top(const kam_memmap_t *map, kam_u64 len,
                                     kam_u64 start, kam_u64 end) {
    kam_u64 best = 0;
    kam_u32 i;
    for (i = 0; i < map->count; i++) {
        const kam_mementry_t *e = &map->entries[i];
        kam_u64 lo = e->base > start ? e->base : start;
        kam_u64 hi = e->base + e->len < end ? e->base + e->len : end;
        kam_u64 at;
        if (e->type != KAM_MEM_FREE || hi < lo || hi - lo < len)
            continue;
        at = (hi - len) & ~(kam_u64)4095u;
        if (at >= lo && at > best)
            best = at;
    }
    return best;
}

#endif
