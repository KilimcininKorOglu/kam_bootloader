#ifndef KAM_LINUX_H
#define KAM_LINUX_H

/* Start a Linux kernel through its EFI stub, the entry the kernel
 * documents for every architecture. The kernel is a PE image: the caller
 * loads it with LoadImage. The command line goes into LoadOptions. The
 * initrd is offered as EFI_LOAD_FILE2 on the LINUX_EFI_INITRD_MEDIA_GUID
 * device path, where kernels look for it since version 5.7. */

#include "efi.h"

#define KAM_LINUX_CMDLINE_MAX 512u

/* cmdline: ASCII, may be empty. initrd: open file or 0. Returns only when
 * the kernel does not take over; everything installed is removed again. */
kam_status_t kam_linux_start(kam_boot_services_t *bs, kam_handle_t kernel,
                             const char *cmdline, kam_file_proto_t *initrd);

#endif
