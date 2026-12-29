/* KAM changes to the setup disc of Windows, see winiso.h. The WIM format is
 * described in "Windows Imaging File Format (WIM)" of Microsoft. */

#include "kam/winiso.h"
#include "kam/crypt.h"
#include "kam/lzx.h"
#include "kam/udf.h"

#define KAM_WIM_HEAD 208u
#define KAM_WIM_RES 24u    /* bytes of the description of a resource */
#define KAM_WIM_LOOKUP 50u /* bytes of an entry of the lookup table */
#define KAM_WIM_SHA1 20u
#define KAM_WIM_MAX (128u << 20) /* bytes of the file list of an image */

/* Places in the header. */
#define KAM_WIM_TABLE 48u
#define KAM_WIM_BOOT_LIST 96u
#define KAM_WIM_BOOT_INDEX 120u
#define KAM_WIM_CHECKS 124u

/* Flags of a resource, and of the file. */
#define KAM_WIM_META 2u
#define KAM_WIM_PACKED 4u
#define KAM_WIM_LZX 0x40000u

/* A file in the list of an image, up to its name. */
#define KAM_DE_HEAD 102u
#define KAM_DE_BELOW 16u /* where the list of a directory starts */
#define KAM_DE_TIMES 40u
#define KAM_DE_HASH 64u
#define KAM_DE_STREAMS 96u
#define KAM_DE_NAME 100u

/* The section of cd that has the loader for UEFI. */
#define KAM_CATALOG_EFI 0xEFu

typedef struct kam_wres {
    kam_u64 bytes; /* in the file */
    kam_u64 at;
    kam_u64 size; /* unpacked */
    kam_u32 flags;
} kam_wres_t;

/* The changed boot.wim. */
typedef struct kam_wim {
    kam_win_t *w;
    kam_fs_t *cd;
    kam_node_t file;
    kam_u8 *head; /* its first block */
    kam_u8 *list; /* files of the image that starts */
    kam_u64 used, room;
    kam_u8 *more; /* what follows the old file, in blocks */
    kam_u64 more_used, more_room;
    kam_u64 old_end; /* of the file, in whole blocks */
} kam_wim_t;

static const char kam_no_memory[] = "KAM: out of memory";
static const char kam_bad_wim[] = "KAM: sources/boot.wim on this ISO is broken";
static const char kam_new_wim[] =
    "KAM: this ISO stores sources/boot.wim in a way that KAM does not know";

static const char kam_shell_ini[] = "[LaunchApps]\r\n"
                                    "%SYSTEMROOT%\\System32\\wpeinit.exe\r\n"
                                    "%SYSTEMDRIVE%\\kam.exe\r\n"
                                    "%SYSTEMDRIVE%\\setup.exe\r\n";

/* ---------------- small helpers ---------------- */

static void kam_w_copy(kam_u8 *dst, const kam_u8 *src, kam_u64 n) {
    kam_u64 i;
    for (i = 0; i < n; i++)
        dst[i] = src[i];
}

static void kam_w_zero(kam_u8 *dst, kam_u64 n) {
    kam_u64 i;
    for (i = 0; i < n; i++)
        dst[i] = 0;
}

static void kam_w_put(kam_u8 *p, kam_u64 v, kam_u32 n) {
    for (; n > 0; n--, v >>= 8)
        *p++ = (kam_u8)v;
}

static int kam_w_same(const kam_u8 *a, const kam_u8 *b, kam_u64 n) {
    kam_u64 i;
    for (i = 0; i < n; i++) {
        if (a[i] != b[i])
            return 0;
    }
    return 1;
}

static kam_u64 kam_w_up(kam_u64 v, kam_u64 to) {
    return (v + to - 1) & ~(to - 1);
}

static int kam_w_find(kam_fs_t *cd, const char *path, kam_node_t *n) {
    kam_char16 wide[64];
    return kam_utf16(wide, 64, path) &&
           kam_fs_find(cd, wide, n) == KAM_FS_OK && n->type == KAM_NODE_FILE;
}

static void kam_w_piece(kam_win_t *w, kam_u64 at, kam_u64 bytes,
                        const kam_u8 *data) {
    w->piece[w->count].at = at;
    w->piece[w->count].bytes = bytes;
    w->piece[w->count].data = data;
    w->count++;
}

/* ---------------- resources ---------------- */

static kam_wres_t kam_wres(const kam_u8 *p) {
    kam_wres_t r;
    r.bytes = kam_le64(p) & 0xFFFFFFFFFFFFFFull;
    r.flags = p[7];
    r.at = kam_le64(p + 8);
    r.size = kam_le64(p + 16);
    return r;
}

static void kam_wres_put(kam_u8 *p, const kam_wres_t *r) {
    kam_w_put(p, r->bytes, 7);
    p[7] = (kam_u8)r->flags;
    kam_w_put(p + 8, r->at, 8);
    kam_w_put(p + 16, r->size, 8);
}

/* The pieces of 32KB in the packed resource p. The start of each one but the
 * first is in a table. */
static const char *kam_wim_unpack(kam_wim_t *m, const kam_u8 *p,
                                  const kam_wres_t *r, kam_u8 *out) {
    kam_u64 n = kam_w_up(r->size, KAM_LZX_CHUNK) / KAM_LZX_CHUNK, i;
    kam_u64 base = (n - 1) * 4, from = 0;
    kam_lzx_t *z = m->w->alloc(m->w->ctx, sizeof(*z));
    if (!z)
        return kam_no_memory;
    if (base > r->bytes)
        return kam_bad_wim;
    for (i = 0; i < n; i++) {
        kam_u64 to = i + 1 < n ? kam_le32(p + i * 4) : r->bytes - base;
        kam_u64 at = i * KAM_LZX_CHUNK;
        kam_u64 size = i + 1 < n ? KAM_LZX_CHUNK : r->size - at;
        if (to < from || to > r->bytes - base)
            return kam_bad_wim;
        if (to - from == size) /* it did not get smaller */
            kam_w_copy(out + at, p + base + from, size);
        else if (kam_lzx_unpack(z, p + base + from, to - from, out + at, size))
            return kam_bad_wim;
        from = to;
    }
    return 0;
}

static int kam_wres_ok(const kam_wres_t *r) {
    return r->size != 0 && r->size <= KAM_WIM_MAX && r->bytes <= KAM_WIM_MAX &&
           ((r->flags & KAM_WIM_PACKED) || r->bytes == r->size);
}

/* Read a resource into new memory, with room for more bytes behind it. */
static const char *kam_wim_load(kam_wim_t *m, const kam_wres_t *r,
                                kam_u64 more, kam_u8 **out) {
    kam_u8 *raw;
    if (r->flags & ~(KAM_WIM_META | KAM_WIM_PACKED))
        return kam_new_wim;
    if (!kam_wres_ok(r))
        return kam_bad_wim;
    *out = raw = m->w->alloc(m->w->ctx, r->size + more);
    if (raw && (r->flags & KAM_WIM_PACKED))
        raw = m->w->alloc(m->w->ctx, r->bytes);
    if (!raw)
        return kam_no_memory;
    if (kam_fs_read(m->cd, &m->file, r->at, raw, r->bytes) != KAM_FS_OK)
        return kam_bad_wim;
    return r->flags & KAM_WIM_PACKED ? kam_wim_unpack(m, raw, r, *out) : 0;
}

/* ---------------- the list of files ---------------- */

/* A part of the list at at with its length in front, in units of 8 bytes.
 * 0 = the end of a list, or something broken. */
static kam_u64 kam_de_part(const kam_wim_t *m, kam_u64 at, kam_u64 least) {
    kam_u64 len;
    if (at > m->used || m->used - at < 8)
        return 0;
    len = kam_le64(m->list + at);
    if (len < least || len > m->used - at)
        return 0;
    len = kam_w_up(len, 8);
    return len <= m->used - at ? len : 0;
}

/* The length of the file at at with its streams. 0 as above. */
static kam_u64 kam_de_len(const kam_wim_t *m, kam_u64 at) {
    kam_u64 len = kam_de_part(m, at, KAM_DE_HEAD), all = len;
    kam_u32 n;
    if (len == 0 ||
        kam_le16(m->list + at + KAM_DE_NAME) > len - KAM_DE_HEAD)
        return 0;
    for (n = kam_le16(m->list + at + KAM_DE_STREAMS); n > 0; n--) {
        len = kam_de_part(m, at + all, 8);
        if (len == 0)
            return 0;
        all += len;
    }
    return all;
}

static kam_u32 kam_w_fold(kam_u32 c) {
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

/* Compare the name of the file at at with name, in any case. */
static int kam_de_compare(const kam_wim_t *m, kam_u64 at, const char *name) {
    const kam_u8 *p = m->list + at + KAM_DE_HEAD;
    kam_u32 n = kam_le16(m->list + at + KAM_DE_NAME) / 2, i;
    for (i = 0; i < n && name[i]; i++) {
        kam_u32 a = kam_w_fold(kam_le16(p + i * 2));
        kam_u32 b = kam_w_fold((kam_u8)name[i]);
        if (a != b)
            return a < b ? -1 : 1;
    }
    return i < n ? 1 : name[i] ? -1 : 0;
}

/* The file name in the directory at dir, 0 = there is none. */
static kam_u64 kam_de_child(const kam_wim_t *m, kam_u64 dir,
                            const char *name) {
    kam_u64 at = kam_le64(m->list + dir + KAM_DE_BELOW), len;
    if (at == 0)
        return 0;
    for (; (len = kam_de_len(m, at)) != 0; at += len) {
        if (kam_de_compare(m, at, name) == 0)
            return at;
    }
    return 0;
}

/* The root stands behind the security data. 0 = broken. */
static kam_u64 kam_de_root(const kam_wim_t *m) {
    kam_u64 at = m->used < 8 ? 0 : kam_w_up(kam_le32(m->list), 8);
    if (at < 8)
        at = 8;
    return kam_de_len(m, at) ? at : 0;
}

/* Write a file with the name and the content hash at at. */
static kam_u64 kam_de_write(kam_u8 *p, const kam_u8 *dir, const char *name,
                            const kam_u8 *hash) {
    kam_u32 n = 0, i;
    kam_u64 len;
    while (name[n])
        n++;
    len = kam_w_up(KAM_DE_HEAD + (n + 1) * 2, 8);
    kam_w_zero(p, len);
    kam_w_put(p, len, 8);
    kam_w_put(p + 8, 0x20, 4);       /* a plain file */
    kam_w_put(p + 12, 0xFFFFFFFFu, 4); /* no security data */
    kam_w_copy(p + KAM_DE_TIMES, dir + KAM_DE_TIMES, 24);
    kam_w_copy(p + KAM_DE_HASH, hash, KAM_WIM_SHA1);
    kam_w_put(p + KAM_DE_NAME, n * 2, 2);
    for (i = 0; i < n; i++)
        p[KAM_DE_HEAD + i * 2] = (kam_u8)name[i];
    return len;
}

/* Add a file to the directory at dir. Its list moves to the end, because
 * there is no room where it is. The names stay in order. */
static const char *kam_de_add(kam_wim_t *m, kam_u64 dir, const char *name,
                              const kam_u8 *hash) {
    kam_u64 from = kam_le64(m->list + dir + KAM_DE_BELOW), at = from, len;
    kam_u64 to = kam_w_up(m->used, 8), split = 0, bytes;
    for (; (len = kam_de_len(m, at)) != 0; at += len) {
        if (split == 0 && kam_de_compare(m, at, name) > 0)
            split = at;
    }
    if (from == 0 || at > m->used - 8 || kam_le64(m->list + at) != 0)
        return kam_bad_wim;
    if (split == 0)
        split = at;
    bytes = at - from + 1024; /* the new one is far smaller */
    if (to > m->room || bytes > m->room - to)
        return kam_bad_wim;
    kam_w_zero(m->list + m->used, to - m->used);
    kam_w_put(m->list + dir + KAM_DE_BELOW, to, 8);
    kam_w_copy(m->list + to, m->list + from, split - from);
    to += split - from;
    to += kam_de_write(m->list + to, m->list + dir, name, hash);
    kam_w_copy(m->list + to, m->list + split, at - split);
    to += at - split;
    kam_w_zero(m->list + to, 8);
    m->used = to + 8;
    return 0;
}

/* ---------------- what follows the old file ---------------- */

/* Put n bytes behind the old file. */
static kam_wres_t kam_wim_append(kam_wim_t *m, const kam_u8 *p, kam_u64 n,
                                 kam_u32 flags) {
    kam_wres_t r;
    r.at = m->old_end + m->more_used;
    r.bytes = r.size = n;
    r.flags = flags;
    kam_w_copy(m->more + m->more_used, p, n);
    m->more_used += kam_w_up(n, 16);
    return r;
}

static void kam_lookup_put(kam_u8 *p, const kam_wres_t *r,
                           const kam_u8 *hash) {
    kam_wres_put(p, r);
    kam_w_put(p + 24, 1, 2); /* part */
    kam_w_put(p + 26, 1, 4); /* used once */
    kam_w_copy(p + 30, hash, KAM_WIM_SHA1);
}

/* The copy of the program that knows the ISO. */
static const char *kam_win_program(kam_win_t *w, kam_u8 **out) {
    kam_u8 *p = w->alloc(w->ctx, w->program_bytes);
    kam_usize i, k, room = sizeof(kam_win_target_t);
    if (!p)
        return kam_no_memory;
    kam_w_copy(p, w->program, w->program_bytes);
    *out = p;
    for (i = 0; i + room <= w->program_bytes; i += 8) {
        if (!kam_w_same(p + i, (const kam_u8 *)KAM_WIN_MAGIC, 16))
            continue;
        kam_w_put(p + i + 16, w->iso_bytes, 8);
        for (k = 0; w->path[k]; k++) {
            if (k + 1 >= KAM_WIN_PATH)
                return "KAM: the path of this ISO is too long";
            kam_w_put(p + i + 24 + k * 2, w->path[k], 2);
        }
        return 0;
    }
    return "KAM: the program for Windows is broken";
}

/* Put both files into the image. entry gets their two lookup entries. */
static const char *kam_wim_files(kam_wim_t *m, kam_u8 *entry) {
    kam_u64 root = kam_de_root(m), dir;
    kam_u8 hash[2][KAM_HASH_MAX], *program = 0;
    kam_u64 n = sizeof(kam_shell_ini) - 1;
    kam_wres_t r;
    const char *why;
    dir = root ? kam_de_child(m, root, "Windows") : 0;
    dir = dir ? kam_de_child(m, dir, "System32") : 0;
    if (!dir)
        return kam_bad_wim;
    if (!kam_de_child(m, root, "setup.exe") ||
        kam_de_child(m, dir, "winpeshl.ini") ||
        kam_de_child(m, root, "kam.exe"))
        return "KAM: this ISO starts Windows in its own way, not with the "
               "setup of Microsoft";
    why = kam_win_program(m->w, &program);
    if (why)
        return why;
    kam_hash_two(KAM_HASH_SHA1, program, m->w->program_bytes, "", 0, hash[0]);
    kam_hash_two(KAM_HASH_SHA1, kam_shell_ini, n, "", 0, hash[1]);
    why = kam_de_add(m, root, "kam.exe", hash[0]);
    if (!why)
        why = kam_de_add(m, dir, "winpeshl.ini", hash[1]);
    r = kam_wim_append(m, program, m->w->program_bytes, 0);
    kam_lookup_put(entry, &r, hash[0]);
    r = kam_wim_append(m, (const kam_u8 *)kam_shell_ini, n, 0);
    kam_lookup_put(entry + KAM_WIM_LOOKUP, &r, hash[1]);
    return why;
}

/* The entry of the table for the old list of files gets the new one. */
static const char *kam_wim_table(kam_u8 *table, kam_u64 size,
                                 const kam_wres_t *old, const kam_wres_t *new,
                                 const kam_u8 *hash) {
    kam_u64 at;
    for (at = 0; at + KAM_WIM_LOOKUP <= size; at += KAM_WIM_LOOKUP) {
        kam_wres_t r = kam_wres(table + at);
        if ((r.flags & KAM_WIM_META) && r.at == old->at) {
            kam_wres_put(table + at, new);
            kam_w_copy(table + at + 30, hash, KAM_WIM_SHA1);
            return 0;
        }
    }
    return kam_bad_wim;
}

/* ---------------- the file ---------------- */

/* A file in one part, packed with LZX, that has an image to start. */
static int kam_wim_known(const kam_u8 *h) {
    return kam_le32(h + 12) == 0x10D00u && kam_le16(h + 42) == 1 &&
           kam_le32(h + 20) == KAM_LZX_CHUNK &&
           (kam_le32(h + 16) & KAM_WIM_LZX) &&
           kam_le32(h + KAM_WIM_BOOT_INDEX) != 0;
}

/* Read the first block and check it. */
static const char *kam_wim_open(kam_wim_t *m) {
    static const kam_u8 magic[8] = {'M', 'S', 'W', 'I', 'M', 0, 0, 0};
    m->head = m->w->alloc(m->w->ctx, KAM_UDF_BLOCK);
    if (!m->head)
        return kam_no_memory;
    if (m->file.size < KAM_UDF_BLOCK ||
        kam_fs_read(m->cd, &m->file, 0, m->head, KAM_UDF_BLOCK) != KAM_FS_OK ||
        !kam_w_same(m->head, magic, 8) || kam_le32(m->head + 8) != KAM_WIM_HEAD)
        return kam_bad_wim;
    m->old_end = kam_w_up(m->file.size, KAM_UDF_BLOCK);
    return kam_wim_known(m->head) ? 0 : kam_new_wim;
}

/* The list of files and the lookup table, both with room for the new
 * files: the two directory lists are copied, so twice the size is enough. */
static const char *kam_wim_read(kam_wim_t *m, const kam_wres_t *list,
                                const kam_wres_t *table, kam_u8 **entries) {
    const char *why = kam_wim_load(m, list, list->size + 4096, &m->list);
    if (why)
        return why;
    m->used = list->size;
    m->room = list->size * 2 + 4096;
    why = kam_wim_load(m, table, 2 * KAM_WIM_LOOKUP, entries);
    if (why)
        return why;
    if (table->size % KAM_WIM_LOOKUP != 0)
        return kam_bad_wim;
    m->more_room = kam_w_up(m->room + table->size + m->w->program_bytes +
                                KAM_UDF_BLOCK,
                            KAM_UDF_BLOCK);
    m->more = m->w->alloc(m->w->ctx, m->more_room);
    return m->more ? 0 : kam_no_memory;
}

static const char *kam_wim_change(kam_wim_t *m) {
    kam_wres_t list, table, now;
    kam_u8 *entries = 0, hash[KAM_HASH_MAX];
    const char *why = kam_wim_open(m);
    if (why)
        return why;
    list = kam_wres(m->head + KAM_WIM_BOOT_LIST);
    table = kam_wres(m->head + KAM_WIM_TABLE);
    why = kam_wim_read(m, &list, &table, &entries);
    if (!why)
        why = kam_wim_files(m, entries + table.size);
    if (why)
        return why;
    now = kam_wim_append(m, m->list, m->used, KAM_WIM_META);
    kam_hash_two(KAM_HASH_SHA1, m->list, m->used, "", 0, hash);
    why = kam_wim_table(entries, table.size, &list, &now, hash);
    kam_wres_put(m->head + KAM_WIM_BOOT_LIST, &now);
    now = kam_wim_append(m, entries, table.size + 2 * KAM_WIM_LOOKUP, 0);
    kam_wres_put(m->head + KAM_WIM_TABLE, &now);
    /* The checksums of the old file, which are optional. */
    kam_w_zero(m->head + KAM_WIM_CHECKS, KAM_WIM_RES);
    return why;
}

/* ---------------- the disc ---------------- */

/* The big file with the new Windows. Nothing reads it before Windows runs. */
static int kam_win_install(kam_fs_t *cd, kam_node_t *n) {
    return kam_w_find(cd, "/sources/install.wim", n) ||
           kam_w_find(cd, "/sources/install.esd", n) ||
           kam_w_find(cd, "/sources/install.swm", n);
}

kam_win_kind_t kam_win_look(kam_fs_t *cd) {
    kam_node_t n;
    if (!kam_w_find(cd, "/sources/boot.wim", &n))
        return KAM_WIN_NONE;
    return kam_win_install(cd, &n) ? KAM_WIN_SETUP : KAM_WIN_PE;
}

/* A row of blocks inside of the big file: the new end of boot.wim has to be
 * somewhere on the disc, and all of the disc is in use. */
static kam_u64 kam_win_place(kam_fs_t *cd, kam_u64 bytes) {
    kam_node_t n;
    kam_u64 first = 0, lba = 0, at;
    if (!kam_win_install(cd, &n) || n.size < bytes)
        return 0;
    for (at = 0; at < bytes; at += KAM_UDF_BLOCK) {
        if (kam_fs_where(cd, &n, at, &lba) != KAM_FS_OK)
            return 0;
        if (at == 0)
            first = lba;
        if (lba != first + at / KAM_SECTOR)
            return 0;
    }
    return first * KAM_SECTOR;
}

const char *kam_win_prepare(kam_win_t *w, kam_fs_t *cd) {
    static kam_wim_t m;
    kam_u64 place, bytes, lba = 0;
    kam_u8 *entry = w->alloc(w->ctx, KAM_UDF_BLOCK);
    const char *why;
    m.w = w;
    m.cd = cd;
    m.more_used = 0;
    if (!entry)
        return kam_no_memory;
    if (!kam_w_find(cd, "/sources/boot.wim", &m.file))
        return kam_bad_wim;
    why = kam_wim_change(&m);
    if (why)
        return why;
    bytes = kam_w_up(m.more_used, KAM_UDF_BLOCK);
    place = kam_win_place(cd, bytes);
    if (place == 0 ||
        kam_fs_where(cd, &m.file, 0, &lba) != KAM_FS_OK ||
        kam_udf_grow(cd, &m.file, place / KAM_UDF_BLOCK, bytes, entry) !=
            KAM_FS_OK)
        return kam_new_wim;
    kam_w_piece(w, lba * KAM_SECTOR, KAM_UDF_BLOCK, m.head);
    kam_w_piece(w, place, bytes, m.more);
    kam_w_piece(w, m.file.id * KAM_UDF_BLOCK, KAM_UDF_BLOCK, entry);
    return 0;
}

/* Where the boot catalog names the loader for UEFI: in its first entry, or
 * in that of the section behind it. 0 = nowhere. */
static kam_u32 kam_win_catalog(const kam_u8 *c) {
    if (c[0] != 1 || kam_le16(c + 30) != 0xAA55u)
        return 0;
    if (c[1] == KAM_CATALOG_EFI)
        return 32;
    return (c[64] & 0xFEu) == 0x90u && c[65] == KAM_CATALOG_EFI ? 96 : 0;
}

void kam_win_no_prompt(kam_win_t *w, kam_fs_t *cd) {
    static const char loader[] = "/efi/microsoft/boot/efisys_noprompt.bin";
    kam_u8 *b = w->alloc(w->ctx, KAM_UDF_BLOCK);
    kam_u64 lba = 0;
    kam_node_t n;
    kam_u32 at;
    if (!b || !kam_w_find(cd, loader, &n) ||
        kam_fs_where(cd, &n, 0, &lba) != KAM_FS_OK ||
        kam_blk_read(cd->blk, 17 * KAM_UDF_BLOCK, b, KAM_UDF_BLOCK) ||
        !kam_w_same(b + 7, (const kam_u8 *)"EL TORITO", 9))
        return;
    at = kam_le32(b + 71);
    if (kam_blk_read(cd->blk, (kam_u64)at * KAM_UDF_BLOCK, b, KAM_UDF_BLOCK) ||
        !kam_win_catalog(b))
        return;
    kam_w_put(b + kam_win_catalog(b) + 8, lba * KAM_SECTOR / KAM_UDF_BLOCK, 4);
    kam_w_piece(w, (kam_u64)at * KAM_UDF_BLOCK, KAM_UDF_BLOCK, b);
}
