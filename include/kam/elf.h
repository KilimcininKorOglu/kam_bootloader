#ifndef KAM_ELF_H
#define KAM_ELF_H

/* Minimal ELF64 loader shared by the BIOS and UEFI paths.
 * prepare() validates and describes PT_LOAD segments; the caller owns
 * the destination pages (fixed layout on BIOS, AllocatePages on UEFI);
 * commit() copies file bytes and zeroes the BSS tail. */

#include "types.h"

#define KAM_ELF_MAGIC0 0x7Fu
#define KAM_ELF_MAGIC1 'E'
#define KAM_ELF_MAGIC2 'L'
#define KAM_ELF_MAGIC3 'F'
#define KAM_ELF_CLASS64 2u
#define KAM_ELF_DATA_LE 1u
#define KAM_ELF_TYPE_EXEC 2u
#define KAM_ELF_PT_LOAD 1u
#define KAM_ELF_MAXSEG 8u
#define KAM_ELF_PAGE 4096u

/* The only machine this build can run (EM_X86_64 / EM_AARCH64). */
#if defined(__aarch64__) || defined(_M_ARM64)
#define KAM_ELF_MACHINE 183u
#else
#define KAM_ELF_MACHINE 62u
#endif

typedef struct kam_elf_hdr {
    kam_u8 ident[16];
    kam_u16 type;
    kam_u16 machine;
    kam_u32 version;
    kam_u64 entry;
    kam_u64 phoff;
    kam_u64 shoff;
    kam_u32 flags;
    kam_u16 ehsize;
    kam_u16 phentsize;
    kam_u16 phnum;
    kam_u16 shentsize;
    kam_u16 shnum;
    kam_u16 shstrndx;
} kam_elf_hdr_t;

typedef struct kam_elf_phdr {
    kam_u32 type;
    kam_u32 flags;
    kam_u64 offset;
    kam_u64 vaddr;
    kam_u64 paddr;
    kam_u64 filesz;
    kam_u64 memsz;
    kam_u64 align;
} kam_elf_phdr_t;

typedef struct kam_seg {
    kam_u64 paddr;
    kam_u64 filesz;
    kam_u64 memsz;
    kam_u64 offset;
} kam_seg_t;

KAM_STATIC_ASSERT(sizeof(kam_elf_hdr_t) == 64, elf_hdr_size);
KAM_STATIC_ASSERT(sizeof(kam_elf_phdr_t) == 56, elf_phdr_size);

/* [off, off + len) lies inside [0, size). Cannot overflow. */
static inline int kam_elf_inside(kam_u64 off, kam_u64 len, kam_u64 size) {
    return off <= size && len <= size - off;
}

static inline int kam_elf_ident_ok(const kam_elf_hdr_t *h) {
    return h->ident[0] == KAM_ELF_MAGIC0 && h->ident[1] == KAM_ELF_MAGIC1 &&
           h->ident[2] == KAM_ELF_MAGIC2 && h->ident[3] == KAM_ELF_MAGIC3 &&
           h->ident[4] == KAM_ELF_CLASS64 && h->ident[5] == KAM_ELF_DATA_LE;
}

static inline int kam_elf_header_ok(const kam_u8 *img, kam_usize img_size) {
    const kam_elf_hdr_t *h = (const kam_elf_hdr_t *)img;
    if (img_size < sizeof(kam_elf_hdr_t) || !kam_elf_ident_ok(h))
        return 0;
    return h->type == KAM_ELF_TYPE_EXEC && h->machine == KAM_ELF_MACHINE &&
           h->phentsize == sizeof(kam_elf_phdr_t) &&
           kam_elf_inside(h->phoff,
                          (kam_u64)h->phnum * sizeof(kam_elf_phdr_t),
                          img_size);
}

/* The memory range must end below the last page of the address space, so
 * callers can round it up to a page. */
static inline int kam_elf_segment_ok(const kam_elf_phdr_t *p,
                                     kam_usize img_size) {
    return p->paddr != 0 && p->filesz <= p->memsz &&
           kam_elf_inside(p->offset, p->filesz, img_size) &&
           kam_elf_inside(p->paddr, p->memsz, ~(kam_u64)0 - KAM_ELF_PAGE);
}

/* Commit order would silently let a later segment rewrite an earlier one. */
static inline int kam_elf_overlaps(const kam_elf_phdr_t *p,
                                   const kam_seg_t *segs, kam_usize n) {
    kam_usize k;
    for (k = 0; k < n; k++) {
        if (p->paddr < segs[k].paddr + segs[k].memsz &&
            segs[k].paddr < p->paddr + p->memsz)
            return 1;
    }
    return 0;
}

/* Entry must land inside the file-backed part of a segment. */
static inline int kam_elf_entry_ok(kam_u64 entry, const kam_seg_t *segs,
                                   kam_usize n) {
    kam_usize k;
    for (k = 0; k < n; k++) {
        if (entry >= segs[k].paddr && entry - segs[k].paddr < segs[k].filesz)
            return 1;
    }
    return 0;
}

/* Validate image, fill segs, return entry point (0 = invalid). */
static inline kam_u64 kam_elf_prepare(const kam_u8 *img, kam_usize img_size,
                                      kam_seg_t *segs, kam_usize *nseg_out) {
    const kam_elf_hdr_t *h = (const kam_elf_hdr_t *)img;
    const kam_elf_phdr_t *p;
    kam_usize i, n = 0;

    if (!kam_elf_header_ok(img, img_size))
        return 0;
    p = (const kam_elf_phdr_t *)(img + h->phoff);
    for (i = 0; i < h->phnum; i++, p++) {
        if (p->type != KAM_ELF_PT_LOAD)
            continue;
        if (n >= KAM_ELF_MAXSEG || !kam_elf_segment_ok(p, img_size) ||
            kam_elf_overlaps(p, segs, n))
            return 0;
        segs[n].paddr = p->paddr;
        segs[n].filesz = p->filesz;
        segs[n].memsz = p->memsz;
        segs[n].offset = p->offset;
        n++;
    }
    if (!kam_elf_entry_ok(h->entry, segs, n))
        return 0;
    *nseg_out = n;
    return h->entry;
}

/* Copy file bytes to their physical addresses, zero the BSS tail. */
static inline void kam_elf_commit(const kam_u8 *img, const kam_seg_t *segs,
                                  kam_usize nseg) {
    kam_usize i, j;
    for (i = 0; i < nseg; i++) {
        kam_u8 *dst = (kam_u8 *)segs[i].paddr;
        for (j = 0; j < segs[i].filesz; j++)
            dst[j] = img[segs[i].offset + j];
        for (j = segs[i].filesz; j < segs[i].memsz; j++)
            dst[j] = 0;
    }
}

#endif
