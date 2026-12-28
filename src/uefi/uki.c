/* KAM-UKI: fixture with the PE sections of a unified kernel image (UAPI.5).
 * A UKI takes its own command line only when the loader passes none. */

#include "kam/efi.h"
#include "kam/console.h"

#define KAM_UKI_CMDLINE "root=/dev/test quiet"

__attribute__((used, section(".linux"))) static const char kam_uki_linux[] =
    "kernel";
__attribute__((used, section(".osrel"))) static const char kam_uki_osrel[] =
    "ID=kamuki\nPRETTY_NAME=\"KAM test UKI\"\n";
__attribute__((used, section(".uname"))) static const char kam_uki_uname[] =
    "6.13.1";
__attribute__((used, section(".cmdline"))) static const char kam_uki_line[] =
    KAM_UKI_CMDLINE "\n";

/* shim refuses a .data section without file content (test-secboot-*). */
__attribute__((used)) static kam_u32 kam_data_content = 1;

/* The own command line with one more word from the menu. */
static int kam_edited(const kam_loaded_image_t *li) {
    static const char want[] = KAM_UKI_CMDLINE " kam-last";
    const kam_char16 *s = (const kam_char16 *)li->load_options;
    kam_usize i;
    if (li->load_options_size != sizeof(want) * 2)
        return 0;
    for (i = 0; i < sizeof(want); i++) {
        if (s[i] != (kam_char16)want[i])
            return 0;
    }
    return 1;
}

kam_status_t uki_main(kam_handle_t image, kam_system_table_t *st) {
    kam_loaded_image_t *li = 0;
    if (KAM_EFI_ERROR(st->boot->handle_proto(image, &KAM_GUID_LOADED_IMAGE,
                                             (void **)&li)))
        return KAM_EFI_UNSUPPORTED;
    if (li->load_options_size == 0)
        kam_puts(st, "KAM-UKI-OK\n");
    else
        kam_puts(st, kam_edited(li) ? "KAM-UKI-EDITED\n"
                                    : "KAM-UKI has other options\n");
    return KAM_EFI_SUCCESS;
}
