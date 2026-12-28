/* KAM: list the Linux entries (bls.h) of a volume of the boot drive. */

#include "kam/bios_bls.h"

#define KAM_BLS_PATH 1024u

static kam_u8 kam_bls_buf[KAM_BLS_BYTES];
static kam_u8 kam_bls_env[KAM_GRUBENV_BYTES];
static kam_dirent_t kam_bls_item;

kam_fs_status_t kam_bios_find(kam_fs_t *fs, const char *base, const char *path,
                              kam_node_t *node) {
    kam_char16 wide[KAM_BLS_PATH];
    kam_usize n = 0;
    if (!kam_utf16(wide, KAM_BLS_PATH, base))
        return KAM_FS_MISSING;
    while (wide[n])
        n++;
    return kam_utf16(wide + n, KAM_BLS_PATH - n, path)
               ? kam_fs_find(fs, wide, node)
               : KAM_FS_MISSING;
}

/* The start of the grubenv file, at most cap bytes. */
static kam_usize kam_bls_read_env(kam_fs_t *fs, const char *base) {
    kam_node_t f;
    kam_usize n;
    if (kam_bios_find(fs, base, KAM_GRUBENV, &f) != KAM_FS_OK ||
        f.type != KAM_NODE_FILE)
        return 0;
    n = f.size < sizeof(kam_bls_env) ? f.size : sizeof(kam_bls_env);
    return kam_fs_read(fs, &f, 0, kam_bls_env, n) == KAM_FS_OK ? n : 0;
}

static void kam_bls_file(kam_fs_t *fs, const kam_bls_src_t *src) {
    const kam_node_t *f = &kam_bls_item.node;
    if (f->type != KAM_NODE_FILE || !kam_bls_wants(kam_bls_item.name, ".conf"))
        return;
    if (f->size > KAM_BLS_BYTES ||
        kam_fs_read(fs, f, 0, kam_bls_buf, f->size) != KAM_FS_OK)
        src->list->skipped++;
    else
        kam_bls_add(src, kam_bls_item.name, kam_bls_buf, f->size);
}

/* The entries in base. 0 = there is no such directory. */
static int kam_bls_base_files(kam_fs_t *fs, const char *base,
                              kam_bls_src_t *src) {
    kam_node_t dir;
    kam_u64 pos = 0;
    kam_u32 i;
    if (kam_bios_find(fs, base, KAM_BLS_DIR, &dir) != KAM_FS_OK)
        return 0;
    if (dir.type != KAM_NODE_DIR)
        return 1;
    src->env_size = kam_bls_read_env(fs, base);
    for (i = 0; i < KAM_BLS_FILES; i++) {
        if (kam_fs_next(fs, &dir, &pos, &kam_bls_item) != KAM_FS_OK)
            return 1;
        kam_bls_file(fs, src);
    }
    src->list->skipped++; /* perhaps more files */
    return 1;
}

void kam_bios_bls(kam_fs_t *fs, const char *volume, kam_u32 vol,
                  kam_list_t *list) {
    static char base[KAM_BLS_PATH];
    kam_bls_src_t src = {0};
    kam_u64 pos = 0;
    src.list = list;
    src.arch = "x64";
    src.volume = volume;
    src.vol = vol;
    src.env = kam_bls_env;
    while (kam_fs_system(fs, &pos, base, sizeof(base) - 8) == KAM_FS_OK) {
        kam_usize n = 0, k;
        kam_u32 i = 0;
        while (base[n])
            n++;
        do { /* "/boot" is the longest base */
            for (k = 0; kam_bls_base(i)[k]; k++)
                base[n + k] = kam_bls_base(i)[k];
            base[n + k] = 0;
        } while (!kam_bls_base_files(fs, base, &src) && ++i < KAM_BLS_BASES);
    }
}
