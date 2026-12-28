/* KAM Linux boot for BIOS. The kernel gets its boot parameters (the "zero
 * page", Documentation/arch/x86/zero-page.rst) below 1MB, where this loader
 * no longer needs the memory. */

#include "kam/bios_linux.h"
#include "kam/bios_crypts.h"
#include "kam/bios_addrs.h"
#include "kam/bzimage.h"

#define KAM_ZP_SCREEN 0x000u
#define KAM_ZP_EXT_INITRD 0x0C0u
#define KAM_ZP_EXT_INITRD_SIZE 0x0C4u
#define KAM_ZP_E820_COUNT 0x1E8u
#define KAM_ZP_HEADER 0x1F1u
#define KAM_ZP_VID_MODE 0x1FAu
#define KAM_ZP_LOADER 0x210u
#define KAM_ZP_CODE32 0x214u
#define KAM_ZP_INITRD 0x218u
#define KAM_ZP_INITRD_SIZE 0x21Cu
#define KAM_ZP_CMDLINE 0x228u
#define KAM_ZP_E820 0x2D0u
#define KAM_ZP_BYTES 4096u
#define KAM_ZP_E820_MAX 128u
KAM_STATIC_ASSERT(KAM_MEMMAP_MAX <= KAM_ZP_E820_MAX, zero_page_map_size);

#define KAM_VID_NORMAL 0xFFFFu
#define KAM_LOADER_UNKNOWN 0xFFu /* KAM has no assigned number */

/* struct screen_info: an 80x25 text screen. */
#define KAM_SI_ROW 0x01u
#define KAM_SI_MODE 0x06u
#define KAM_SI_COLS 0x07u
#define KAM_SI_EGA_BX 0x0Au
#define KAM_SI_ROWS 0x0Eu
#define KAM_SI_IS_VGA 0x0Fu
#define KAM_SI_POINTS 0x10u

/* A file and the place it goes to. */
typedef struct kam_piece {
    kam_node_t node;
    kam_u64 at;
} kam_piece_t;

/* The files of the initrd, one after another. The kernel looks for the next
 * archive on a multiple of 4 bytes. */
#define KAM_INITRD_ALIGN 4u
typedef struct kam_ramdisk_files {
    kam_node_t node[KAM_INITRD_MAX];
    kam_usize count;
    kam_u64 at;
    kam_u64 size;
} kam_ramdisk_files_t;

static kam_u64 kam_initrd_padded(kam_u64 at) {
    return (at + KAM_INITRD_ALIGN - 1) & ~(kam_u64)(KAM_INITRD_ALIGN - 1);
}

static void kam_set32(kam_u8 *p, kam_u32 v) {
    int i;
    for (i = 0; i < 4; i++)
        p[i] = (kam_u8)(v >> (8 * i));
}

static const char *kam_piece_find(const kam_linux_boot_t *b,
                                  const kam_char16 *path, kam_node_t *node,
                                  const char *missing) {
    kam_fs_status_t s = kam_fs_find(b->fs, path, node);
    if (s == KAM_FS_OK && node->type == KAM_NODE_FILE)
        return 0;
    return s == KAM_FS_OK || s == KAM_FS_MISSING
               ? missing
               : "KAM: the boot files are unreadable";
}

static const char *kam_find_initrd(const kam_linux_boot_t *b,
                                   kam_ramdisk_files_t *ird) {
    const kam_char16 *path = b->initrd;
    ird->count = 0;
    ird->size = 0;
    for (; path[0]; path = kam_path_next(path)) {
        kam_node_t *node = &ird->node[ird->count];
        const char *why = "KAM: too many initrd files";
        if (ird->count < KAM_INITRD_MAX)
            why = kam_piece_find(b, path, node, "KAM: initrd file missing");
        if (!why && node->size >= b->top - kam_initrd_padded(ird->size))
            why = "KAM: the initrd does not fit in free RAM";
        if (why)
            return why;
        ird->size = kam_initrd_padded(ird->size) + node->size;
        ird->count++;
    }
    return 0;
}

/* As high as the kernel allows, above the memory it runs in. */
static const char *kam_place_initrd(const kam_linux_boot_t *b,
                                    const kam_bz_t *k, kam_u64 above,
                                    kam_ramdisk_files_t *ird) {
    kam_u64 end = k->initrd_end < b->top ? k->initrd_end : b->top;
    ird->at = 0;
    if (ird->size == 0)
        return 0;
    if (ird->size < end)
        ird->at = kam_memmap_top(b->map, ird->size, above, end);
    return ird->at ? 0 : "KAM: the initrd does not fit in free RAM";
}

static const char *kam_load_initrd(const kam_linux_boot_t *b,
                                   const kam_ramdisk_files_t *ird) {
    kam_u8 *dst = (kam_u8 *)ird->at;
    kam_u64 at = 0;
    kam_usize i;
    for (i = 0; i < ird->count; i++) {
        while (at != kam_initrd_padded(at))
            dst[at++] = 0;
        if (kam_fs_read(b->fs, &ird->node[i], 0, dst + at,
                        ird->node[i].size) != KAM_FS_OK)
            return "KAM: initrd file unreadable";
        at += ird->node[i].size;
    }
    return 0;
}

static void kam_fill_screen(kam_u8 *si, kam_u8 row) {
    si[KAM_SI_ROW] = row;
    si[KAM_SI_MODE] = 3;
    si[KAM_SI_COLS] = 80;
    si[KAM_SI_EGA_BX] = 3; /* 256KB of video memory */
    si[KAM_SI_ROWS] = 25;
    si[KAM_SI_IS_VGA] = 1;
    si[KAM_SI_POINTS] = 16;
}

/* The kernel has the same entries without the flags. */
static void kam_fill_map(kam_u8 *zp, const kam_memmap_t *map) {
    kam_u32 i;
    zp[KAM_ZP_E820_COUNT] = (kam_u8)map->count;
    for (i = 0; i < map->count; i++) {
        kam_u8 *e = zp + KAM_ZP_E820 + i * 20u;
        kam_set32(e, (kam_u32)map->entries[i].base);
        kam_set32(e + 4, (kam_u32)(map->entries[i].base >> 32));
        kam_set32(e + 8, (kam_u32)map->entries[i].len);
        kam_set32(e + 12, (kam_u32)(map->entries[i].len >> 32));
        kam_set32(e + 16, map->entries[i].type);
    }
}

/* 0x0202 + the byte at 0x0201 is the end of the header. */
static void kam_copy_header(kam_u8 *zp, const kam_u8 *head) {
    kam_u32 end = KAM_BZ_MAGIC + head[KAM_BZ_JUMP_LEN];
    kam_u32 i;
    for (i = KAM_ZP_HEADER; i < end && i < KAM_BZ_HEAD; i++)
        zp[i] = head[i];
}

static void kam_fill_params(const kam_linux_boot_t *b, const kam_u8 *head,
                            kam_u64 kernel, const kam_ramdisk_files_t *ird) {
    kam_u8 *zp = (kam_u8 *)KAM_LINUX_PARAMS;
    kam_u8 *cmdline = (kam_u8 *)KAM_LINUX_CMDLINE;
    kam_usize i;
    for (i = 0; i < KAM_ZP_BYTES; i++)
        zp[i] = 0;
    kam_copy_header(zp, head);
    kam_fill_screen(zp + KAM_ZP_SCREEN, b->row);
    kam_fill_map(zp, b->map);
    zp[KAM_ZP_VID_MODE] = KAM_VID_NORMAL & 0xFFu;
    zp[KAM_ZP_VID_MODE + 1] = KAM_VID_NORMAL >> 8;
    zp[KAM_ZP_LOADER] = KAM_LOADER_UNKNOWN;
    kam_set32(zp + KAM_ZP_CODE32, (kam_u32)kernel);
    kam_set32(zp + KAM_ZP_INITRD, (kam_u32)ird->at);
    kam_set32(zp + KAM_ZP_EXT_INITRD, (kam_u32)(ird->at >> 32));
    kam_set32(zp + KAM_ZP_INITRD_SIZE, (kam_u32)ird->size);
    kam_set32(zp + KAM_ZP_EXT_INITRD_SIZE, (kam_u32)(ird->size >> 32));
    kam_set32(zp + KAM_ZP_CMDLINE, KAM_LINUX_CMDLINE);
    for (i = 0; b->cmdline[i]; i++)
        cmdline[i] = (kam_u8)b->cmdline[i];
    cmdline[i] = 0;
}

/* The protocol wants flat segments with these selectors: code 0x10, data
 * 0x18, interrupts off, the parameters in RSI. */
__attribute__((noreturn)) static void kam_enter(kam_u64 entry) {
    static const kam_u64 gdt[4] = {0, 0, 0x00AF9A000000FFFFull,
                                   0x00CF92000000FFFFull};
    struct __attribute__((packed)) {
        kam_u16 limit;
        kam_u64 base;
    } ptr = {sizeof(gdt) - 1, (kam_u64)gdt};
    __asm__ volatile("cli\n\t"
                     "cld\n\t"
                     "lgdt %0\n\t"
                     "movl $0x18, %%eax\n\t"
                     "movl %%eax, %%ds\n\t"
                     "movl %%eax, %%es\n\t"
                     "movl %%eax, %%fs\n\t"
                     "movl %%eax, %%gs\n\t"
                     "movl %%eax, %%ss\n\t"
                     "pushq $0x10\n\t"
                     "pushq %1\n\t"
                     "lretq"
                     :
                     : "m"(ptr), "c"(entry), "S"((kam_u64)KAM_LINUX_PARAMS)
                     : "rax", "memory");
    __builtin_unreachable();
}

static const char *kam_load_pieces(const kam_linux_boot_t *b,
                                   const kam_bz_t *k, const kam_piece_t *kernel,
                                   const kam_ramdisk_files_t *ird) {
    if (kam_fs_read(b->fs, &kernel->node, k->setup, (void *)kernel->at,
                    k->payload) != KAM_FS_OK)
        return "KAM: kernel file unreadable";
    return ird->at ? kam_load_initrd(b, ird) : 0;
}

static const char *kam_read_head(const kam_linux_boot_t *b,
                                 const kam_piece_t *kernel, kam_u8 *head,
                                 kam_bz_t *k) {
    kam_usize n = 0;
    const char *why;
    if (kernel->node.size < KAM_BZ_HEAD)
        return "KAM: not a Linux kernel";
    if (kam_fs_read(b->fs, &kernel->node, 0, head, KAM_BZ_HEAD) != KAM_FS_OK)
        return "KAM: kernel file unreadable";
    why = kam_bz_parse(head, kernel->node.size, k);
    while (b->cmdline[n])
        n++;
    if (!why && n > kam_bz_cmdline_max(head))
        why = "KAM: the command line is too long for this kernel";
    return why;
}

const char *kam_bios_linux(const kam_linux_boot_t *b) {
    static kam_u8 head[KAM_BZ_HEAD];
    static kam_piece_t kernel;
    static kam_ramdisk_files_t ird;
    kam_bz_t k;
    const char *why =
        kam_piece_find(b, b->path, &kernel.node, "KAM: kernel file missing");
    if (!why)
        why = kam_find_initrd(b, &ird);
    if (!why)
        why = kam_read_head(b, &kernel, head, &k);
    if (why)
        return why;
    kernel.at = kam_bz_place(b->map, &k, b->top);
    if (kernel.at == 0)
        return "KAM: kernel does not fit in free RAM";
    why = kam_place_initrd(b, &k, kernel.at + k.window, &ird);
    if (!why)
        why = kam_load_pieces(b, &k, &kernel, &ird);
    if (why)
        return why;
    kam_fill_params(b, head, kernel.at, &ird);
    kam_crypts_wipe();
    kam_enter(kernel.at + KAM_BZ_ENTRY_64);
}
