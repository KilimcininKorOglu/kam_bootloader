#ifndef KAM_WINISO_H
#define KAM_WINISO_H

/* The setup disc of Windows as a file. Its loader puts sources/boot.wim into
 * RAM and starts the Windows in it, which then looks for the disc. The drive
 * that KAM shows to the firmware is gone by then. So KAM shows a longer
 * boot.wim, with a small program (src/windows/attach.c) that attaches the
 * ISO file again, and a winpeshl.ini that starts it before the setup. The
 * file on the disk stays as it is. */

#include "fs.h"

#define KAM_WIN_PIECES 4u
#define KAM_WIN_PATH 512u /* characters of the path of the ISO, with the end */

typedef enum kam_win_kind {
    KAM_WIN_NONE,
    KAM_WIN_PE,   /* starts from RAM alone, needs no disc */
    KAM_WIN_SETUP /* needs the disc again */
} kam_win_kind_t;

/* What the program searches for. The loader finds it by its magic. */
#define KAM_WIN_MAGIC "KAM-ISO-TARGET-1"
typedef struct kam_win_target {
    kam_u8 magic[16];
    kam_u64 bytes; /* of the ISO */
    kam_char16 path[KAM_WIN_PATH]; /* '\' first, without a drive */
} kam_win_target_t;

typedef struct kam_win {
    /* Memory that stays until Windows runs. 0 = there is none. */
    void *(*alloc)(void *ctx, kam_usize n);
    void *ctx;
    const kam_u8 *program;
    kam_usize program_bytes;
    const kam_char16 *path;
    kam_u64 iso_bytes;
    kam_u32 count;
    kam_overlay_t piece[KAM_WIN_PIECES]; /* the bytes to show instead */
} kam_win_t;

/* What the disc is. cd comes from kam_udf_mount. */
kam_win_kind_t kam_win_look(kam_fs_t *cd);

/* Fill the pieces. The caller sets what stands before count. Returns 0, or
 * why it is not possible. */
const char *kam_win_prepare(kam_win_t *w, kam_fs_t *cd);

/* Skip "press any key to boot from CD", when the disc has a loader without
 * that question. */
void kam_win_no_prompt(kam_win_t *w, kam_fs_t *cd);

#endif
