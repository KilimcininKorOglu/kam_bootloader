/* KAM Secure Boot support: SecureBoot variable, shim, SBAT. */

#include "kam/secure.h"
#include "kam/memmap.h"

/* EFI_RUNTIME_SERVICES up to GetVariable. */
typedef struct kam_runtime {
    kam_u8 hdr[24];
    void *time[4];
    void *virtual_map[2];
    kam_status_t (*get_variable)(const kam_char16 *name,
                                 const kam_guid_t *vendor, kam_u32 *attrs,
                                 kam_usize *size, void *data);
} kam_runtime_t;

KAM_STATIC_ASSERT(sizeof(kam_runtime_t) == 80, runtime_size);

/* EFI_SECURITY2_ARCH_PROTOCOL (PI specification): LoadImage asks it. */
typedef struct kam_security2 kam_security2_t;
typedef kam_status_t (*kam_file_auth_fn)(const kam_security2_t *self,
                                         const void *path, void *file,
                                         kam_usize size, kam_u8 policy);
struct kam_security2 {
    kam_file_auth_fn file_auth;
};

/* First member of shim's protocol. shim uses the System V convention. */
typedef struct kam_shim_lock {
    kam_status_t(KAM_KERNEL_ABI *verify)(void *file, kam_u32 size);
} kam_shim_lock_t;

static const kam_guid_t KAM_GUID_GLOBAL_VARIABLE = {
    0x8BE4DF61, 0x93CA, 0x11D2,
    {0xAA, 0x0D, 0x00, 0xE0, 0x98, 0x03, 0x2B, 0x8C}};
static const kam_guid_t KAM_GUID_SECURITY2 = {
    0x94AB2F58, 0x1438, 0x4EF1,
    {0x91, 0x52, 0x18, 0x94, 0x1A, 0x3A, 0x0E, 0x68}};
static const kam_guid_t KAM_GUID_SHIM_LOCK = {
    0x605DAB50, 0xE046, 0x4300,
    {0xAB, 0xB6, 0x3D, 0xD8, 0x10, 0xDD, 0x8B, 0x23}};

/* shim refuses a second stage without this section. The generation of kam
 * goes up with every release that fixes a Secure Boot bypass. */
__attribute__((used, section(".sbat"))) static const char KAM_SBAT[] =
    "sbat,1,SBAT Version,sbat,1,"
    "https://github.com/rhboot/shim/blob/main/SBAT.md\n"
    "kam,1,KAM Bootloader,kam,1,"
    "https://github.com/KilimcininKorOglu/kam_bootloader\n";

/* All other variables start as zero, and lld gives a .data section without
 * file content the file offset 0. shim refuses such an image. */
__attribute__((used)) static kam_u32 kam_data_content = 1;

static kam_shim_lock_t *kam_shim;
static kam_file_auth_fn kam_firmware_auth;

int kam_secure_boot(const kam_system_table_t *st) {
    static const kam_char16 name[] = {'S', 'e', 'c', 'u', 'r', 'e',
                                      'B', 'o', 'o', 't', 0};
    const kam_runtime_t *rt = (const kam_runtime_t *)st->runtime;
    kam_u8 on = 0;
    kam_usize size = sizeof(on);
    kam_status_t s =
        rt->get_variable(name, &KAM_GUID_GLOBAL_VARIABLE, 0, &size, &on);
    if (s == KAM_EFI_NOT_FOUND) /* firmware without Secure Boot */
        return 0;
    return KAM_EFI_ERROR(s) || on == 1;
}

/* Stands in for the firmware's check while kam_load_image runs. */
static kam_status_t kam_shim_auth(const kam_security2_t *self,
                                  const void *path, void *file,
                                  kam_usize size, kam_u8 policy) {
    if (file && size <= 0x7FFFFFFFu &&
        kam_shim->verify(file, (kam_u32)size) == KAM_EFI_SUCCESS)
        return KAM_EFI_SUCCESS;
    return kam_firmware_auth(self, path, file, size, policy);
}

kam_status_t kam_load_image(kam_boot_services_t *bs, kam_handle_t parent,
                            const void *path, kam_handle_t *out) {
    kam_security2_t *sec = 0;
    kam_status_t s;
    if (KAM_EFI_ERROR(bs->locateproto(&KAM_GUID_SHIM_LOCK, 0,
                                      (void **)&kam_shim)) ||
        KAM_EFI_ERROR(bs->locateproto(&KAM_GUID_SECURITY2, 0, (void **)&sec)))
        return bs->load_image(0, parent, path, 0, 0, out);
    kam_firmware_auth = sec->file_auth;
    sec->file_auth = kam_shim_auth;
    s = bs->load_image(0, parent, path, 0, 0, out);
    sec->file_auth = kam_firmware_auth;
    return s;
}
