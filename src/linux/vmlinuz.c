/* KAM Linux fixture: a PE image that asks its loader for the same things
 * the EFI stub of a real kernel asks for. It checks the command line in
 * LoadOptions and fetches the initrd through LoadFile2, then reports.
 * `make test-linux-real` boots an actual kernel. */

#include "kam/efi.h"
#include "kam/console.h"

static const char KAM_WANT_CMDLINE[] = "kam-test console=ttyS0";
static const char KAM_WANT_INITRD[] = "KAM-INITRD-DATA";

static const kam_initrd_path_t kam_path = KAM_INITRD_PATH_INIT;

/* shim refuses a .data section without file content (test-secboot-*). */
__attribute__((used)) static kam_u32 kam_data_content = 1;

static int kam_cmdline_ok(const kam_loaded_image_t *li) {
    const kam_char16 *s = (const kam_char16 *)li->load_options;
    kam_usize i;
    if (!s || li->load_options_size != sizeof(KAM_WANT_CMDLINE) * 2)
        return 0;
    for (i = 0; i < sizeof(KAM_WANT_CMDLINE); i++) {
        if (s[i] != (kam_char16)KAM_WANT_CMDLINE[i])
            return 0;
    }
    return 1;
}

static int kam_initrd_ok(kam_boot_services_t *bs) {
    static char buf[64];
    const void *path = &kam_path;
    kam_load_file2_t *lf = 0;
    kam_handle_t handle = 0;
    kam_usize size = 0, i;

    if (KAM_EFI_ERROR(
            bs->locate_devpath(&KAM_GUID_LOAD_FILE2, &path, &handle)) ||
        KAM_EFI_ERROR(
            bs->handle_proto(handle, &KAM_GUID_LOAD_FILE2, (void **)&lf)))
        return 0;
    if (lf->load_file(lf, path, 0, &size, 0) != KAM_EFI_BUFFER_TOO_SMALL ||
        size != sizeof(KAM_WANT_INITRD) - 1)
        return 0;
    if (KAM_EFI_ERROR(lf->load_file(lf, path, 0, &size, buf)))
        return 0;
    for (i = 0; i < size; i++) {
        if (buf[i] != KAM_WANT_INITRD[i])
            return 0;
    }
    return 1;
}

kam_status_t vmlinuz_main(kam_handle_t image, kam_system_table_t *st) {
    kam_loaded_image_t *li = 0;
    int cmdline, initrd;
    if (KAM_EFI_ERROR(st->boot->handle_proto(image, &KAM_GUID_LOADED_IMAGE,
                                             (void **)&li)))
        return KAM_EFI_UNSUPPORTED;
    cmdline = kam_cmdline_ok(li);
    initrd = kam_initrd_ok(st->boot);
    if (!cmdline)
        kam_puts(st, "KAM-LINUX bad command line\n");
    if (!initrd)
        kam_puts(st, "KAM-LINUX bad initrd\n");
    if (cmdline && initrd)
        kam_puts(st, "KAM-LINUX-OK\n");
    return KAM_EFI_SUCCESS;
}
