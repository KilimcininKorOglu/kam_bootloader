/* KAM: live systems on an ISO file, see isolive.h. */

#include "kam/isolive.h"
#include "kam/menu.h"

#if defined(__aarch64__) || defined(_M_ARM64)
#define KAM_GRUB_CPU "arm64"
#else
#define KAM_GRUB_CPU "x86_64"
#endif

/* s without the directory dir in front, or 0 when it is not in there. */
static const char *kam_below(const char *s, const char *dir) {
    while (*dir && *s == *dir) {
        s++;
        dir++;
    }
    return *dir == 0 && *s == '/' ? s : 0;
}

/* Linux mounts a btrfs volume at its default subvolume, KAM at the top. */
static const char *kam_seen_by_linux(kam_fs_t *fs, const char *path) {
    static char dir[KAM_FS_PATH];
    kam_u64 pos = 0;
    if (!fs || kam_fs_system(fs, &pos, dir, sizeof(dir)) != KAM_FS_OK)
        return path;
    return kam_below(path, dir);
}

/* A sector of an encrypted disk has no place on the disk below. */
static int kam_is_locked(const kam_fs_t *fs) {
    kam_u64 lba = fs->blk->start;
    return fs->blk->place && fs->blk->place(fs->blk->ctx, &lba);
}

/* The path in UTF-8 with '/' between the names, 0 = too long. */
static const char *kam_unix_path(const kam_char16 *path) {
    static char full[KAM_FS_PATH];
    kam_usize i;
    if (!kam_utf8(full, sizeof(full), path))
        return 0;
    for (i = 0; full[i]; i++) {
        if (full[i] == '\\')
            full[i] = '/';
    }
    return full;
}

const char *kam_iso_place(kam_fs_t *fs, const kam_char16 *path,
                          kam_iso_host_t *h) {
    const char *full = kam_unix_path(path);
    const char *seen;
    kam_usize i;
    if (fs && kam_is_locked(fs))
        return "KAM: Linux cannot find an ISO on an encrypted disk";
    h->uuid[0] = 0;
    for (i = 0; fs && i < KAM_FS_ID; i++)
        h->uuid[i] = fs->uuid[i];
    if (!full)
        return "KAM: the path of the ISO is too long";
    seen = kam_seen_by_linux(fs, full);
    if (!seen)
        return "KAM: the ISO is outside of the default subvolume";
    for (i = 0; seen[i]; i++)
        h->path[i] = seen[i];
    h->path[i] = 0;
    return kam_grubcfg_path_ok(h->path)
               ? 0
               : "KAM: the path of the ISO has a space or a special character";
}

static int kam_loop_read(void *ctx, kam_u64 lba, kam_u32 count, kam_u8 *buf) {
    kam_loop_t *l = (kam_loop_t *)ctx;
    return kam_fs_read(l->fs, &l->file, lba * KAM_SECTOR, buf,
                       (kam_u64)count * KAM_SECTOR) != KAM_FS_OK;
}

void kam_loop_blk(kam_blk_t *b, kam_loop_t *l) {
    kam_blk_init(b, kam_loop_read, l, 0, l->file.size / KAM_SECTOR);
}

kam_usize kam_iso_entries(kam_fs_t *iso, const kam_iso_host_t *h,
                          const char *platform, kam_list_t *list) {
    kam_iso_src_t src = {iso, h->path, h->uuid, platform, KAM_GRUB_CPU};
    list->count = 0;
    list->used = 0;
    list->skipped = 0;
    list->inner = 1;
    return kam_grubcfg_read(&src, list);
}
