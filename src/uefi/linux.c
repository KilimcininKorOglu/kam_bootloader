/* KAM Linux boot through the kernel's EFI stub. */

#include "kam/linux.h"
#include "kam/entries.h"

/* EFI_FILE_INFO: 80 bytes + a name of up to 255 characters. */
static kam_u64 kam_initrd_info[(80 + 256 * 2) / 8];
static kam_char16 kam_options[KAM_CMDLINE_CHARS];

/* The protocol comes first: the kernel hands its pointer back to us. */
typedef struct kam_initrd {
    kam_load_file2_t proto;
    kam_file_proto_t *file;
    kam_usize size;
} kam_initrd_t;

static kam_initrd_t kam_initrd;
static const kam_initrd_path_t kam_initrd_path = KAM_INITRD_PATH_INIT;

/* The kernel calls this twice: first without a buffer to learn the size,
 * then with one. The file goes straight into the kernel's buffer. */
static kam_status_t kam_initrd_load(kam_load_file2_t *self, const void *path,
                                    kam_u8 boot_policy, kam_usize *size,
                                    void *buf) {
    kam_initrd_t *ird = (kam_initrd_t *)self;
    kam_usize got = ird->size;
    kam_status_t s;
    (void)path;
    if (boot_policy)
        return KAM_EFI_UNSUPPORTED;
    if (!buf || *size < ird->size) {
        *size = ird->size;
        return KAM_EFI_BUFFER_TOO_SMALL;
    }
    s = ird->file->setpos(ird->file, 0);
    if (!KAM_EFI_ERROR(s))
        s = ird->file->read(ird->file, &got, buf);
    if (!KAM_EFI_ERROR(s) && got != ird->size)
        s = KAM_EFI_DEVICE_ERROR;
    *size = got;
    return s;
}

static kam_status_t kam_initrd_open(kam_file_proto_t *file) {
    kam_file_info_t *info = (kam_file_info_t *)kam_initrd_info;
    kam_usize size = sizeof(kam_initrd_info);
    kam_status_t s = file->getinfo(file, &KAM_GUID_FILE_INFO, &size, info);
    if (KAM_EFI_ERROR(s))
        return s;
    kam_initrd.proto.load_file = kam_initrd_load;
    kam_initrd.file = file;
    kam_initrd.size = info->filesize;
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

/* The stub reads its command line as UTF-16 from the loaded image. */
static kam_status_t kam_set_cmdline(kam_boot_services_t *bs,
                                    kam_handle_t kernel, const char *cmdline) {
    kam_loaded_image_t *li = 0;
    kam_usize n = 0;
    kam_status_t s = bs->handle_proto(kernel, &KAM_GUID_LOADED_IMAGE,
                                      (void **)&li);
    if (KAM_EFI_ERROR(s))
        return s;
    for (; cmdline[n]; n++) {
        if (n + 1 >= KAM_CMDLINE_CHARS)
            return KAM_EFI_UNSUPPORTED;
        kam_options[n] = (kam_char16)(kam_u8)cmdline[n];
    }
    kam_options[n] = 0;
    li->load_options = kam_options;
    li->load_options_size = (kam_u32)((n + 1) * sizeof(kam_char16));
    return KAM_EFI_SUCCESS;
}

kam_status_t kam_linux_start(kam_boot_services_t *bs, kam_handle_t kernel,
                             const char *cmdline, kam_file_proto_t *initrd) {
    kam_handle_t handle = 0;
    kam_status_t s = kam_set_cmdline(bs, kernel, cmdline);
    if (!KAM_EFI_ERROR(s) && initrd)
        s = kam_initrd_open(initrd);
    if (!KAM_EFI_ERROR(s) && initrd)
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
