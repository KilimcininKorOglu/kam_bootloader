/* KAM-START: fixture that starts \EFI\KAM\grubx64.efi of its own volume, as
 * the default loader of a real ESP does. Not every firmware has a shell that
 * could do it. */

#include "kam/efi.h"
#include "kam/console.h"
#include "kam/devpath.h"

#define KAM_START_BYTES 512u

static const kam_char16 KAM_START_FILE[] = {
    '\\', 'E', 'F', 'I', '\\', 'K', 'A', 'M', '\\', 'g', 'r', 'u', 'b', 'x',
    '6',  '4', '.', 'e', 'f', 'i', 0};

/* The device path of the volume with the file behind it. 0 = too long. */
static int kam_start_path(kam_u8 *out, const kam_u8 *volume) {
    const kam_usize bytes = 4 + sizeof(KAM_START_FILE);
    kam_usize n = kam_devpath_len(volume), i;
    if (n == 0 || n + bytes + 4 > KAM_START_BYTES)
        return 0;
    for (i = 0; i < n; i++)
        out[i] = volume[i];
    out[n] = 4; /* a file path node */
    out[n + 1] = 4;
    out[n + 2] = (kam_u8)bytes;
    out[n + 3] = 0;
    for (i = 0; i < sizeof(KAM_START_FILE) / 2; i++) {
        out[n + 4 + i * 2] = (kam_u8)KAM_START_FILE[i];
        out[n + 5 + i * 2] = 0;
    }
    n += bytes;
    out[n] = 0x7F;
    out[n + 1] = 0xFF;
    out[n + 2] = 4;
    out[n + 3] = 0;
    return 1;
}

kam_status_t start_main(kam_handle_t image, kam_system_table_t *st) {
    static kam_u8 path[KAM_START_BYTES];
    kam_boot_services_t *bs = st->boot;
    kam_loaded_image_t *li = 0;
    void *volume = 0;
    kam_handle_t child = 0;
    if (KAM_EFI_ERROR(
            bs->handle_proto(image, &KAM_GUID_LOADED_IMAGE, (void **)&li)) ||
        KAM_EFI_ERROR(
            bs->handle_proto(li->dev_handle, &KAM_GUID_DEVPATH, &volume)) ||
        !kam_start_path(path, (const kam_u8 *)volume) ||
        KAM_EFI_ERROR(bs->load_image(0, image, path, 0, 0, &child))) {
        kam_puts(st, "KAM-START failed\n");
        return KAM_EFI_NOT_FOUND;
    }
    return bs->start_image(child, 0, 0);
}
