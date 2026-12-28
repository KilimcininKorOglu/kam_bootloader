/* KAM file system layer: paths, symbolic links, names. */

#include "kam/fs.h"

#define KAM_LINKS_MAX 16u
#define KAM_DEPTH_MAX 24u

/* ---------------- text ---------------- */

static kam_usize kam_len8(const char *s) {
    kam_usize n = 0;
    while (s[n])
        n++;
    return n;
}

/* Take one character off *s. Broken UTF-8 gives U+FFFD. */
static kam_u32 kam_utf8_take(const char **s) {
    kam_u32 c = (kam_u8) * (*s)++;
    kam_u32 more = c < 0xC0 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
    if (c < 0x80)
        return c;
    if (more == 0)
        return 0xFFFDu;
    c &= 0x3Fu >> more;
    for (; more > 0; more--) {
        if (((kam_u8) * *s & 0xC0u) != 0x80u)
            return 0xFFFDu;
        c = (c << 6) | ((kam_u8) * (*s)++ & 0x3Fu);
    }
    return c > 0x10FFFFu ? 0xFFFDu : c;
}

int kam_utf16(kam_char16 *dst, kam_usize cap, const char *src) {
    kam_usize n = 0;
    while (*src) {
        kam_u32 c = kam_utf8_take(&src);
        if (n + 2 >= cap)
            return 0;
        if (c > 0xFFFFu) {
            dst[n++] = (kam_char16)(0xD800u + ((c - 0x10000u) >> 10));
            c = 0xDC00u + ((c - 0x10000u) & 0x3FFu);
        }
        dst[n++] = (kam_char16)c;
    }
    dst[n] = 0;
    return 1;
}

static kam_u32 kam_utf16_take(const kam_char16 **s) {
    kam_u32 c = *(*s)++;
    if (c >= 0xD800u && c < 0xDC00u && **s >= 0xDC00u && **s < 0xE000u)
        c = 0x10000u + ((c - 0xD800u) << 10) + (*(*s)++ - 0xDC00u);
    return c;
}

int kam_utf8(char *dst, kam_usize cap, const kam_char16 *src) {
    kam_usize n = 0;
    while (*src) {
        kam_u32 c = kam_utf16_take(&src);
        kam_u32 more = c < 0x80 ? 0 : c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
        if (n + more + 1 >= cap)
            return 0;
        dst[n++] = (char)(more == 0 ? c
                                    : (0xFF00u >> (more + 1) & 0xFFu) |
                                          c >> (6 * more));
        while (more-- > 0)
            dst[n++] = (char)(0x80u | (c >> (6 * more) & 0x3Fu));
    }
    dst[n] = 0;
    return 1;
}

static char kam_fold8(char c) {
    return (char)(c >= 'a' && c <= 'z' ? c - 32 : c);
}

/* The first n bytes of part are the name. */
static int kam_name_is(const char *part, kam_usize n, const char *name,
                       int fold) {
    kam_usize i;
    for (i = 0; i < n; i++) {
        if (part[i] != name[i] &&
            (!fold || kam_fold8(part[i]) != kam_fold8(name[i])))
            return 0;
    }
    return name[n] == 0;
}

void kam_fs_label(char *dst, const kam_u8 *src, kam_usize n) {
    kam_usize i;
    for (i = 0; i < n && src[i]; i++)
        dst[i] = (char)src[i];
    while (i > 0 && dst[i - 1] == ' ')
        i--;
    dst[i] = 0;
}

void kam_fs_uuid(char *dst, const kam_u8 *src) {
    static const char hex[] = "0123456789abcdef";
    kam_usize i;
    for (i = 0; i < 16; i++) {
        if (i == 4 || i == 6 || i == 8 || i == 10)
            *dst++ = '-';
        *dst++ = hex[src[i] >> 4];
        *dst++ = hex[src[i] & 15];
    }
    *dst = 0;
}

int kam_fs_is(const kam_fs_t *fs, const char *want) {
    kam_usize n = kam_len8(want);
    if (n == 0)
        return 0;
    return kam_name_is(want, n, fs->uuid, 1) ||
           kam_name_is(want, n, fs->label, 0);
}

/* ---------------- volume ---------------- */

kam_fs_status_t kam_fs_mount(kam_fs_t *fs, kam_blk_t *b) {
    static kam_fs_status_t (*const mount[])(kam_fs_t *) = {
        kam_ext_mount,  kam_xfs_mount,   kam_btrfs_mount,
        kam_ntfs_mount, kam_exfat_mount, kam_fat_mount};
    kam_usize i, k;
    for (i = 0; i < sizeof(mount) / sizeof(mount[0]); i++) {
        kam_fs_status_t s;
        for (k = 0; k < sizeof(*fs); k++)
            ((kam_u8 *)fs)[k] = 0;
        fs->blk = b;
        s = mount[i](fs);
        if (s != KAM_FS_MISSING)
            return s;
    }
    return KAM_FS_MISSING;
}

static int kam_is_dots(const char *s) {
    return s[0] == '.' && (s[1] == 0 || (s[1] == '.' && s[2] == 0));
}

kam_fs_status_t kam_fs_next(kam_fs_t *fs, const kam_node_t *dir, kam_u64 *pos,
                            kam_dirent_t *out) {
    kam_fs_status_t s;
    do {
        s = fs->ops->next(fs, dir, pos, out);
    } while (s == KAM_FS_OK && kam_is_dots(out->name));
    return s == KAM_FS_OK ? fs->ops->stat(fs, &out->node) : s;
}

kam_fs_status_t kam_fs_read(kam_fs_t *fs, const kam_node_t *node, kam_u64 at,
                            void *dst, kam_u64 n) {
    if (at > node->size || n > node->size - at)
        return KAM_FS_BROKEN;
    return n ? fs->ops->read(fs, node, at, (kam_u8 *)dst, n) : KAM_FS_OK;
}

kam_node_type_t kam_mode_type(kam_u32 mode) {
    switch (mode & 0xF000u) {
    case 0x8000u:
        return KAM_NODE_FILE;
    case 0x4000u:
        return KAM_NODE_DIR;
    case 0xA000u:
        return KAM_NODE_LINK;
    default:
        return KAM_NODE_OTHER;
    }
}

/* A run of blocks to dst. */
static int kam_fs_copy(kam_fs_t *fs, kam_u64 byte, kam_u8 *dst, kam_u64 n) {
    kam_u64 i;
    if (byte)
        return kam_blk_read(fs->blk, byte, dst, n);
    for (i = 0; i < n; i++)
        dst[i] = 0;
    return 0;
}

kam_fs_status_t kam_fs_read_map(kam_fs_t *fs, kam_fs_map_fn map,
                                kam_u32 block, const kam_node_t *node,
                                kam_u64 at, kam_u8 *dst, kam_u64 n) {
    while (n > 0) {
        kam_u64 in = at % block;
        kam_u64 now;
        kam_run_t run;
        kam_fs_status_t s = map(fs, node, at / block, &run);
        if (s != KAM_FS_OK)
            return s;
        now = run.count * block - in;
        if (now > n)
            now = n;
        if (kam_fs_copy(fs, run.block ? run.block * block + in : 0, dst, now))
            return KAM_FS_BROKEN;
        dst += now;
        at += now;
        n -= now;
    }
    return KAM_FS_OK;
}

kam_fs_status_t kam_fs_where(kam_fs_t *fs, const kam_node_t *node, kam_u64 at,
                             kam_u64 *lba) {
    kam_u64 byte = 0;
    kam_fs_status_t s;
    if (node->type != KAM_NODE_FILE || at > node->size ||
        KAM_SECTOR > node->size - at)
        return KAM_FS_BROKEN;
    s = fs->ops->where(fs, node, at, &byte);
    if (s != KAM_FS_OK)
        return s;
    if (byte % KAM_SECTOR != 0 || byte >= fs->blk->bytes)
        return KAM_FS_BROKEN;
    *lba = fs->blk->start + byte / KAM_SECTOR;
    if (fs->blk->place && fs->blk->place(fs->blk->ctx, lba))
        return KAM_FS_UNSUPPORTED;
    return KAM_FS_OK;
}

kam_fs_status_t kam_fs_system(kam_fs_t *fs, kam_u64 *pos, char *path,
                              kam_usize cap) {
    if (fs->ops->system)
        return fs->ops->system(fs, pos, path, cap);
    path[0] = 0;
    return (*pos)++ == 0 ? KAM_FS_OK : KAM_FS_MISSING;
}

/* ---------------- paths ---------------- */

/* Directories from the start of a path down to the current one: not every
 * file system stores "..". */
typedef struct kam_trail {
    kam_node_t node[KAM_DEPTH_MAX];
    kam_usize depth; /* index of the current node */
    kam_u32 links;
} kam_trail_t;

/* Find the entry of dir whose name is the first n bytes of part. */
static kam_fs_status_t kam_fs_lookup(kam_fs_t *fs, const kam_node_t *dir,
                                     const char *part, kam_usize n,
                                     kam_node_t *out) {
    kam_u64 pos = 0;
    kam_fs_status_t s;
    while ((s = fs->ops->next(fs, dir, &pos, &fs->entry)) == KAM_FS_OK) {
        if (kam_name_is(part, n, fs->entry.name, fs->fold) ||
            (fs->entry.alt[0] && kam_name_is(part, n, fs->entry.alt, 1))) {
            *out = fs->entry.node;
            return fs->ops->stat(fs, out);
        }
    }
    return s;
}

/* Put the target of a link in front of the rest of the path. */
static kam_fs_status_t kam_fs_follow(kam_fs_t *fs, kam_trail_t *t,
                                     const kam_node_t *link,
                                     const char *rest) {
    kam_usize n = kam_len8(rest), i;
    kam_fs_status_t s;
    if (++t->links > KAM_LINKS_MAX || link->size + n + 2 > KAM_FS_PATH)
        return KAM_FS_BROKEN;
    s = kam_fs_read(fs, link, 0, fs->link, link->size);
    if (s != KAM_FS_OK)
        return s;
    fs->link[link->size] = '/';
    for (i = 0; i <= n; i++)
        fs->link[link->size + 1 + i] = rest[i];
    for (i = 0; i < link->size + n + 2; i++)
        fs->path[i] = fs->link[i];
    if (fs->path[0] == '/') {
        while (t->depth > 0 && !t->node[t->depth].top)
            t->depth--;
    }
    return KAM_FS_OK;
}

/* One component. *p moves behind it, or to the start of a followed link. */
static kam_fs_status_t kam_fs_step(kam_fs_t *fs, kam_trail_t *t,
                                   const char **p) {
    const char *part = *p;
    kam_node_t hit;
    kam_usize n = 0;
    kam_fs_status_t s;
    while (part[n] && part[n] != '/')
        n++;
    *p = part + n;
    if (t->node[t->depth].type != KAM_NODE_DIR)
        return KAM_FS_MISSING;
    if (kam_name_is(part, n, ".", 0))
        return KAM_FS_OK;
    if (kam_name_is(part, n, "..", 0)) {
        if (t->depth > 0)
            t->depth--;
        return KAM_FS_OK;
    }
    s = kam_fs_lookup(fs, &t->node[t->depth], part, n, &hit);
    if (s != KAM_FS_OK)
        return s;
    if (hit.type == KAM_NODE_LINK) {
        s = kam_fs_follow(fs, t, &hit, part + n);
        *p = fs->path;
        return s;
    }
    if (t->depth + 1 >= KAM_DEPTH_MAX)
        return KAM_FS_UNSUPPORTED;
    t->node[++t->depth] = hit;
    return KAM_FS_OK;
}

kam_fs_status_t kam_fs_find(kam_fs_t *fs, const kam_char16 *path,
                            kam_node_t *out) {
    kam_trail_t t;
    const char *p = fs->path;
    kam_usize i;
    if (!kam_utf8(fs->path, sizeof(fs->path), path))
        return KAM_FS_MISSING;
    for (i = 0; fs->path[i]; i++) {
        if (fs->path[i] == '\\')
            fs->path[i] = '/';
    }
    t.depth = 0;
    t.links = 0;
    t.node[0] = fs->root;
    for (;;) {
        kam_fs_status_t s;
        while (*p == '/')
            p++;
        if (*p == 0)
            break;
        s = kam_fs_step(fs, &t, &p);
        if (s != KAM_FS_OK)
            return s;
    }
    *out = t.node[t.depth];
    return KAM_FS_OK;
}
