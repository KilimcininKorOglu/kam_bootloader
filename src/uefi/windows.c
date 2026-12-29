/* KAM setup disc of Windows: joins winiso.c, the CD drive and the program
 * that runs in the setup. */

#include "kam/windows.h"
#include "kam/fsdriver.h"
#include "kam/udf.h"

#include "attach.h" /* kam_attach_exe, made by winiso.mk */

typedef struct kam_win_work {
    kam_blk_t blk;
    kam_fs_t fs;
    kam_win_t win;
} kam_win_work_t;

static void *kam_win_alloc(void *ctx, kam_usize n) {
    kam_win_drive_t *d = (kam_win_drive_t *)ctx;
    void *p = 0;
    if (d->blocks == KAM_WIN_BLOCKS ||
        KAM_EFI_ERROR(d->bs->alloc_pool(KAM_EFI_LOADER_DATA, n, &p)))
        return 0;
    d->block[d->blocks++] = p;
    return p;
}

/* What the drive has to show instead of the bytes of the file. */
static const char *kam_win_changes(kam_win_work_t *k, const kam_char16 *path,
                                   kam_u64 bytes) {
    kam_win_t *w = &k->win;
    w->program = kam_attach_exe;
    w->program_bytes = sizeof(kam_attach_exe);
    w->path = path;
    w->iso_bytes = bytes;
    return kam_win_prepare(w, &k->fs);
}

kam_win_kind_t kam_win_drive_open(kam_boot_services_t *bs, kam_handle_t host,
                                  const kam_char16 *path, kam_file_proto_t *f,
                                  kam_win_drive_t *d) {
    kam_u64 bytes = kam_file_bytes(f);
    kam_win_work_t *k;
    kam_win_kind_t kind;
    d->bs = bs;
    d->cd = 0;
    d->why = 0;
    d->blocks = 0;
    k = (kam_win_work_t *)kam_win_alloc(d, sizeof(*k));
    if (!k)
        return KAM_WIN_NONE;
    kam_blk_init(&k->blk, kam_file_sectors, f, 0, bytes / KAM_SECTOR);
    if (kam_udf_mount(&k->fs, &k->blk) != KAM_FS_OK)
        return KAM_WIN_NONE;
    kind = kam_win_look(&k->fs);
    if (kind != KAM_WIN_NONE && !kam_fsdrv_windows(bs, host)) {
        d->why = "KAM: a Windows ISO starts only from an NTFS or exFAT "
                 "partition";
        /* One that needs no disc can start from RAM. */
        return kind == KAM_WIN_PE ? KAM_WIN_NONE : kind;
    }
    if (kind == KAM_WIN_NONE)
        return kind;
    k->win.alloc = kam_win_alloc;
    k->win.ctx = d;
    k->win.count = 0;
    if (kind == KAM_WIN_SETUP)
        d->why = kam_win_changes(k, path, bytes);
    if (d->why)
        return kind;
    kam_win_no_prompt(&k->win, &k->fs);
    if (KAM_EFI_ERROR(kam_cdrom_create(bs, host, f, bytes, k->win.piece,
                                       k->win.count, &d->cd)))
        d->why = "KAM: the firmware takes no CD drive";
    return kind;
}

void kam_win_drive_close(kam_win_drive_t *d) {
    if (d->cd)
        kam_cdrom_destroy(d->cd);
    while (d->blocks > 0)
        d->bs->free_pool(d->block[--d->blocks]);
}
