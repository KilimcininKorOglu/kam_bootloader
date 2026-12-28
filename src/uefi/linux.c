/* KAM Linux boot through the kernel's EFI stub. */

#include "kam/linux.h"
#include "kam/fs.h" /* kam_utf16 */

/* The kernel looks for the next archive on a multiple of 4 bytes. */
#define KAM_INITRD_ALIGN 4u

/* EFI_FILE_INFO: 80 bytes + a name of up to 255 characters. */
static kam_u64 kam_initrd_info[(80 + 256 * 2) / 8];
static kam_char16 kam_options[KAM_CMDLINE_CHARS + 2];

/* The protocol comes first: the kernel hands its pointer back to us. */
typedef struct kam_initrd {
    kam_load_file2_t proto;
    const kam_initrds_t *files;
    kam_usize size[KAM_INITRD_MAX];
    kam_usize total;
} kam_initrd_t;

static kam_initrd_t kam_initrd;
static const kam_initrd_path_t kam_initrd_path = KAM_INITRD_PATH_INIT;

static kam_usize kam_initrd_padded(kam_usize at) {
    return (at + KAM_INITRD_ALIGN - 1) & ~(kam_usize)(KAM_INITRD_ALIGN - 1);
}

static kam_status_t kam_initrd_part(kam_file_proto_t *file, kam_u8 *buf,
                                    kam_usize size) {
    kam_usize got = size;
    kam_status_t s = file->setpos(file, 0);
    if (!KAM_EFI_ERROR(s))
        s = file->read(file, &got, buf);
    return !KAM_EFI_ERROR(s) && got != size ? KAM_EFI_DEVICE_ERROR : s;
}

/* The kernel calls this twice: first without a buffer to learn the size,
 * then with one. The files go straight into the kernel's buffer. */
static kam_status_t kam_initrd_load(kam_load_file2_t *self, const void *path,
                                    kam_u8 boot_policy, kam_usize *size,
                                    void *buf) {
    const kam_initrd_t *ird = (const kam_initrd_t *)self;
    kam_u8 *dst = (kam_u8 *)buf;
    kam_usize at = 0, i;
    kam_status_t s = KAM_EFI_SUCCESS;
    (void)path;
    if (boot_policy)
        return KAM_EFI_UNSUPPORTED;
    if (!buf || *size < ird->total) {
        *size = ird->total;
        return KAM_EFI_BUFFER_TOO_SMALL;
    }
    for (i = 0; i < ird->files->count && !KAM_EFI_ERROR(s); i++) {
        while (at != kam_initrd_padded(at))
            dst[at++] = 0;
        s = kam_initrd_part(ird->files->file[i], dst + at, ird->size[i]);
        at += ird->size[i];
    }
    *size = ird->total;
    return s;
}

static kam_status_t kam_initrd_open(const kam_initrds_t *files) {
    kam_file_info_t *info = (kam_file_info_t *)kam_initrd_info;
    kam_usize i;
    kam_initrd.proto.load_file = kam_initrd_load;
    kam_initrd.files = files;
    kam_initrd.total = 0;
    for (i = 0; i < files->count; i++) {
        kam_file_proto_t *f = files->file[i];
        kam_usize size = sizeof(kam_initrd_info);
        kam_status_t s = f->getinfo(f, &KAM_GUID_FILE_INFO, &size, info);
        if (KAM_EFI_ERROR(s))
            return s;
        kam_initrd.size[i] = info->filesize;
        kam_initrd.total =
            kam_initrd_padded(kam_initrd.total) + info->filesize;
    }
    return KAM_EFI_SUCCESS;
}

/* Both protocols go on one new handle. */
static kam_status_t kam_initrd_install(kam_boot_services_t *bs,
                                       kam_handle_t *handle) {
    kam_status_t s = bs->install_proto(handle, &KAM_GUID_DEVPATH, 0,
                                       (void *)&kam_initrd_path);
    if (KAM_EFI_ERROR(s))
        return s;
    s = bs->install_proto(handle, &KAM_GUID_LOAD_FILE2, 0, &kam_initrd.proto);
    if (KAM_EFI_ERROR(s))
        bs->uninstall_proto(*handle, &KAM_GUID_DEVPATH,
                            (void *)&kam_initrd_path);
    return s;
}

static void kam_initrd_remove(kam_boot_services_t *bs, kam_handle_t handle) {
    bs->uninstall_proto(handle, &KAM_GUID_LOAD_FILE2, &kam_initrd.proto);
    bs->uninstall_proto(handle, &KAM_GUID_DEVPATH, (void *)&kam_initrd_path);
}

kam_status_t kam_set_cmdline(kam_boot_services_t *bs, kam_handle_t kernel,
                             const char *cmdline) {
    kam_loaded_image_t *li = 0;
    kam_status_t s = bs->handle_proto(kernel, &KAM_GUID_LOADED_IMAGE,
                                      (void **)&li);
    if (KAM_EFI_ERROR(s))
        return s;
    if (!kam_utf16(kam_options, KAM_CMDLINE_CHARS + 2, cmdline))
        return KAM_EFI_UNSUPPORTED;
    li->load_options = kam_options;
    li->load_options_size =
        (kam_u32)((kam_strlen16(kam_options) + 1) * sizeof(kam_char16));
    return KAM_EFI_SUCCESS;
}

kam_status_t kam_linux_start(kam_boot_services_t *bs, kam_handle_t kernel,
                             const char *cmdline,
                             const kam_initrds_t *initrd) {
    kam_handle_t handle = 0;
    kam_status_t s = kam_set_cmdline(bs, kernel, cmdline);
    if (!KAM_EFI_ERROR(s) && initrd->count)
        s = kam_initrd_open(initrd);
    if (!KAM_EFI_ERROR(s) && initrd->count)
        s = kam_initrd_install(bs, &handle);
    if (KAM_EFI_ERROR(s)) {
        bs->unload_image(kernel);
        return s;
    }
    s = bs->start_image(kernel, 0, 0);
    if (handle)
        kam_initrd_remove(bs, handle);
    return s;
}
