/* KAM Linux fixture: a PE image that asks its loader for the same things
 * the EFI stub of a real kernel asks for. It checks the command line in
 * LoadOptions and fetches the initrd through LoadFile2, then reports.
 * `make test-linux-real` boots an actual kernel. */

#include "kam/efi.h"
#include "kam/console.h"

static const char KAM_WANT_CMDLINE[] = "kam-test console=ttyS0";
static const char KAM_WANT_LAST[] = " kam-last";
/* One file, or two with the second on a multiple of 4 bytes. */
static const char KAM_WANT_INITRD[] = "KAM-INITRD-DATA\0KAM-SECOND";
#define KAM_WANT_ONE 15u
#define KAM_WANT_TWO (sizeof(KAM_WANT_INITRD) - 1)

static const kam_initrd_path_t kam_path = KAM_INITRD_PATH_INIT;

/* shim refuses a .data section without file content (test-secboot-*). */
__attribute__((used)) static kam_u32 kam_data_content = 1;

/* n characters of s are the ASCII text want. */
static int kam_same(const kam_char16 *s, const char *want, kam_usize n) {
    kam_usize i;
    for (i = 0; i < n; i++) {
        if (s[i] != (kam_char16)want[i])
            return 0;
    }
    return 1;
}

/* The wanted text alone, or with more text that ends in KAM_WANT_LAST. */
static int kam_cmdline_ok(const kam_loaded_image_t *li) {
    const kam_char16 *s = (const kam_char16 *)li->load_options;
    kam_usize n = li->load_options_size / 2; /* with the terminator */
    if (!s || n < sizeof(KAM_WANT_CMDLINE) ||
        !kam_same(s, KAM_WANT_CMDLINE, sizeof(KAM_WANT_CMDLINE) - 1))
        return 0;
    if (n == sizeof(KAM_WANT_CMDLINE))
        return s[n - 1] == 0;
    return n >= sizeof(KAM_WANT_CMDLINE) + sizeof(KAM_WANT_LAST) &&
           kam_same(s + n - sizeof(KAM_WANT_LAST), KAM_WANT_LAST,
                    sizeof(KAM_WANT_LAST));
}

/* Returns the size of the right initrd, 0 = it is wrong. */
static kam_usize kam_initrd_ok(kam_boot_services_t *bs) {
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
        (size != KAM_WANT_ONE && size != KAM_WANT_TWO))
        return 0;
    if (KAM_EFI_ERROR(lf->load_file(lf, path, 0, &size, buf)))
        return 0;
    for (i = 0; i < size; i++) {
        if (buf[i] != KAM_WANT_INITRD[i])
            return 0;
    }
    return size;
}

kam_status_t vmlinuz_main(kam_handle_t image, kam_system_table_t *st) {
    kam_loaded_image_t *li = 0;
    kam_usize initrd;
    int cmdline;
    if (KAM_EFI_ERROR(st->boot->handle_proto(image, &KAM_GUID_LOADED_IMAGE,
                                             (void **)&li)))
        return KAM_EFI_UNSUPPORTED;
    cmdline = kam_cmdline_ok(li);
    initrd = kam_initrd_ok(st->boot);
    if (!cmdline)
        kam_puts(st, "KAM-LINUX bad command line\n");
    if (!initrd)
        kam_puts(st, "KAM-LINUX bad initrd\n");
    if (initrd == KAM_WANT_TWO)
        kam_puts(st, "KAM-LINUX two initrd files\n");
    if (cmdline && initrd)
        kam_puts(st, "KAM-LINUX-OK\n");
    return KAM_EFI_SUCCESS;
}
