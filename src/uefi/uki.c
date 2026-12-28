/* KAM-UKI: fixture with the PE sections of a unified kernel image (UAPI.5).
 * A UKI takes its own command line only when the loader passes none. */

#include "kam/efi.h"
#include "kam/console.h"

__attribute__((used, section(".linux"))) static const char kam_uki_linux[] =
    "kernel";
__attribute__((used, section(".osrel"))) static const char kam_uki_osrel[] =
    "ID=kamuki\nPRETTY_NAME=\"KAM test UKI\"\n";
__attribute__((used, section(".uname"))) static const char kam_uki_uname[] =
    "6.13.1";

kam_status_t uki_main(kam_handle_t image, kam_system_table_t *st) {
    kam_loaded_image_t *li = 0;
    if (KAM_EFI_ERROR(st->boot->handle_proto(image, &KAM_GUID_LOADED_IMAGE,
                                             (void **)&li)))
        return KAM_EFI_UNSUPPORTED;
    kam_puts(st, li->load_options_size ? "KAM-UKI has options\n"
                                       : "KAM-UKI-OK\n");
    return KAM_EFI_SUCCESS;
}
