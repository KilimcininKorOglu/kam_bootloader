#ifndef KAM_LINUX_H
#define KAM_LINUX_H

/* Start a Linux kernel through its EFI stub, the entry the kernel
 * documents for every architecture. The kernel is a PE image: the caller
 * loads it with LoadImage. The command line goes into LoadOptions. The
 * initrd is offered as EFI_LOAD_FILE2 on the LINUX_EFI_INITRD_MEDIA_GUID
 * device path, where kernels look for it since version 5.7. */

#include "efi.h"
#include "entries.h"

/* Open files. The kernel gets them as one initrd, in this order. */
typedef struct kam_initrds {
    kam_file_proto_t *file[KAM_INITRD_MAX];
    kam_usize count;
} kam_initrds_t;

/* Give a loaded image its LoadOptions: the UTF-8 text in UTF-16. */
kam_status_t kam_set_cmdline(kam_boot_services_t *bs, kam_handle_t kernel,
                             const char *cmdline);

/* cmdline: UTF-8, may be empty, below KAM_CMDLINE_CHARS. Returns only when
 * the kernel does not take over; everything installed is removed again. */
kam_status_t kam_linux_start(kam_boot_services_t *bs, kam_handle_t kernel,
                             const char *cmdline, const kam_initrds_t *initrd);

#endif
