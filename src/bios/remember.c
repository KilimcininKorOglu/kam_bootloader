/* KAM: remember the entries that were started last, BIOS side. */

#include "kam/bios_remember.h"
#include "kam/bios_bls.h"
#include "kam/bios_console.h"
#include "kam/state.h"

static kam_state_t kam_state;
static kam_u8 kam_state_buf[KAM_STATE_BYTES];
static int kam_state_writable;
static kam_u64 kam_state_lba; /* of the drive */

/* Returns the size of the file, 0 = there is none. After a crash an ext
 * volume waits for its journal: the file can be read then, not written. */
static kam_usize kam_state_file(const kam_disk_t *disk, kam_fs_t *fs,
                                const char *base, const char *path) {
    static kam_u8 sector[KAM_STATE_BYTES];
    kam_node_t f;
    if (kam_bios_find(fs, base, path, &f) != KAM_FS_OK || f.type != KAM_NODE_FILE ||
        f.size != KAM_STATE_BYTES ||
        kam_fs_read(fs, &f, 0, kam_state_buf, f.size) != KAM_FS_OK)
        return 0;
    /* What is in the sector now is what a write replaces. */
    kam_state_writable =
        disk->ratio == 1 &&
        kam_fs_where(fs, &f, 0, &kam_state_lba) == KAM_FS_OK &&
        kam_disk_read((void *)disk, kam_state_lba, 1, sector) == 0 &&
        kam_state_magic(sector);
    return f.size;
}

void kam_remember_load(const kam_disk_t *disk, kam_fs_t *fs,
                       const char *base, const char *path, kam_list_t *list) {
    kam_usize i;
    for (i = 0; i < list->count; i++) {
        kam_entry_t *e = &list->entries[i];
        kam_usize n = 0;
        while (e->volume[n])
            n++;
        kam_state_id(e, e->volume, n);
    }
    i = kam_state_file(disk, fs, base, path);
    kam_state_read(&kam_state, kam_state_buf, i);
    kam_state_mark(&kam_state, list);
}

/* A drive that takes the write but does not keep it is an error too. */
static int kam_state_store(const kam_disk_t *disk) {
    static kam_u8 back[KAM_STATE_BYTES];
    kam_usize i;
    if (kam_disk_write(disk, kam_state_lba, kam_state_buf) ||
        kam_disk_read((void *)disk, kam_state_lba, 1, back))
        return 0;
    for (i = 0; i < KAM_STATE_BYTES; i++) {
        if (back[i] != kam_state_buf[i])
            return 0;
    }
    return 1;
}

void kam_remember_start(const kam_disk_t *disk, const kam_entry_t *e) {
    if (!kam_state_writable || !kam_state_note(&kam_state, e))
        return;
    kam_state_write(&kam_state, kam_state_buf);
    if (!kam_state_store(disk))
        kam_puts("KAM: STATE not written\n");
}
