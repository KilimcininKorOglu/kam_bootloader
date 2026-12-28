#ifndef KAM_SECURE_H
#define KAM_SECURE_H

/* Secure Boot. The firmware checks every image against its own keys. A
 * loader that was started by shim also accepts what shim accepts: images
 * signed with the key that the user enrolled (MOK). */

#include "efi.h"

/* 1 = the firmware enforces signatures. */
int kam_secure_boot(const kam_system_table_t *st);

/* LoadImage from a device path, with shim's keys next to the firmware's. */
kam_status_t kam_load_image(kam_boot_services_t *bs, kam_handle_t parent,
                            const void *path, kam_handle_t *out);

#endif
