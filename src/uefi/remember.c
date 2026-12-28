/* KAM: remember the entries that were started last, UEFI side. */

#include "kam/remember.h"
#include "kam/bootlog.h"
#include "kam/devpath.h"
#include "kam/state.h"

#define KAM_MODE_READ 1u
#define KAM_MODE_WRITE 3u /* with read, without create */

static const kam_char16 KAM_STATE_PATH[] = {
    '\\', 'K', 'A', 'M', '\\', 'S', 'T', 'A', 'T', 'E', 0};

static kam_state_t kam_state;
/* One byte more than a good file has: a longer one shows. */
static kam_u8 kam_state_buf[KAM_STATE_BYTES + 1];

/* The partition alone tells the volume: the path to its disk changes with
 * the port of a USB stick. */
static void kam_entry_id(kam_boot_services_t *bs, kam_entry_t *e) {
    void *path = 0;
    const kam_u8 *place;
    kam_usize n = 0;
    if (e->dev &&
        !KAM_EFI_ERROR(bs->handle_proto(e->dev, &KAM_GUID_DEVPATH, &path)) &&
        path) {
        place = kam_devpath_volume((const kam_u8 *)path, &n);
        kam_state_id(e, place, n);
        return;
    }
    while (e->volume[n])
        n++;
    kam_state_id(e, e->volume, n);
}

static kam_usize kam_state_file(kam_file_proto_t *root) {
    kam_file_proto_t *f = 0;
    kam_usize n = sizeof(kam_state_buf);
    if (KAM_EFI_ERROR(root->open(root, &f, KAM_STATE_PATH, KAM_MODE_READ, 0)))
        return 0;
    if (KAM_EFI_ERROR(f->read(f, &n, kam_state_buf)))
        n = 0;
    f->close(f);
    return n;
}

void kam_remember_load(kam_boot_services_t *bs, kam_file_proto_t *root,
                       kam_list_t *list) {
    kam_usize i;
    for (i = 0; i < list->count; i++)
        kam_entry_id(bs, &list->entries[i]);
    kam_state_read(&kam_state, kam_state_buf, kam_state_file(root));
    kam_state_mark(&kam_state, list);
}

void kam_remember_start(kam_file_proto_t *root, const kam_entry_t *e) {
    kam_file_proto_t *f = 0;
    kam_usize n = KAM_STATE_BYTES;
    kam_status_t s, closed;
    if (!kam_state_note(&kam_state, e))
        return;
    kam_state_write(&kam_state, kam_state_buf);
    s = root->open(root, &f, KAM_STATE_PATH, KAM_MODE_WRITE, 0);
    if (!KAM_EFI_ERROR(s)) {
        s = f->write(f, &n, kam_state_buf);
        closed = f->close(f);
        s = KAM_EFI_ERROR(s) ? s : closed;
    }
    if (KAM_EFI_ERROR(s))
        kam_log("KAM: STATE not written\n");
}
