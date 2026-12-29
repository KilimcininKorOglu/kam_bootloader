#ifndef KAM_EFI_H
#define KAM_EFI_H

/* KAM minimal UEFI definitions. */

#include "types.h"

typedef kam_u16 kam_char16; /* UEFI wide char */

typedef struct kam_guid {
    kam_u32 data1;
    kam_u16 data2;
    kam_u16 data3;
    kam_u8  data4[8];
} kam_guid_t;

static inline int kam_guid_eq(const kam_guid_t *a, const kam_guid_t *b) {
    const kam_u8 *x = (const kam_u8 *)a, *y = (const kam_u8 *)b;
    kam_usize i;
    for (i = 0; i < sizeof(*a); i++) {
        if (x[i] != y[i])
            return 0;
    }
    return 1;
}

typedef void *kam_handle_t;

/* EFI_STATUS: top bit = error. */
typedef kam_uintn kam_status_t;
#define KAM_EFI_SUCCESS            ((kam_status_t)0)
#define KAM_EFI_ERROR_BIT          ((kam_status_t)1 << (sizeof(kam_status_t) * 8 - 1))
#define KAM_EFI_INVALID_PARAMETER  (KAM_EFI_ERROR_BIT | 2)
#define KAM_EFI_BAD_BUFFER_SIZE    (KAM_EFI_ERROR_BIT | 4)
#define KAM_EFI_BUFFER_TOO_SMALL   (KAM_EFI_ERROR_BIT | 5)
#define KAM_EFI_MEDIA_CHANGED      (KAM_EFI_ERROR_BIT | 13)
#define KAM_EFI_OUT_OF_RESOURCES   (KAM_EFI_ERROR_BIT | 9)
#define KAM_EFI_NOT_FOUND         (KAM_EFI_ERROR_BIT | 14)
#define KAM_EFI_ACCESS_DENIED      (KAM_EFI_ERROR_BIT | 15)
#define KAM_EFI_SECURITY_VIOLATION (KAM_EFI_ERROR_BIT | 26)
#define KAM_EFI_UNSUPPORTED        (KAM_EFI_ERROR_BIT | 3)
#define KAM_EFI_DEVICE_ERROR       (KAM_EFI_ERROR_BIT | 7)
#define KAM_EFI_WRITE_PROTECTED    (KAM_EFI_ERROR_BIT | 8)
#define KAM_EFI_WARN_DELETE_FAILURE ((kam_status_t)2)

#define KAM_EFI_ERROR(s) (((kam_status_t)(s) & KAM_EFI_ERROR_BIT) != 0)

struct kam_simple_text_out;

/* SIMPLE_TEXT_OUTPUT_PROTOCOL: only what we need. */
typedef kam_status_t (*kam_text_out_fn)(
    struct kam_simple_text_out *self, const kam_char16 *str);
typedef kam_status_t (*kam_text_reset_fn)(
    struct kam_simple_text_out *self, kam_u8 extended);
typedef kam_status_t (*kam_text_query_fn)(
    struct kam_simple_text_out *self, kam_usize mode, kam_usize *cols,
    kam_usize *rows);
typedef kam_status_t (*kam_text_attr_fn)(
    struct kam_simple_text_out *self, kam_usize attr);
typedef kam_status_t (*kam_text_clear_fn)(struct kam_simple_text_out *self);
typedef kam_status_t (*kam_text_cursor_fn)(
    struct kam_simple_text_out *self, kam_usize col, kam_usize row);
typedef kam_status_t (*kam_text_show_fn)(
    struct kam_simple_text_out *self, kam_u8 visible);

typedef struct kam_text_mode {
    kam_i32 max_mode;
    kam_i32 mode;
    kam_i32 attribute;
    kam_i32 col;
    kam_i32 row;
    kam_u8  cursor;
} kam_text_mode_t;

typedef struct kam_simple_text_out {
    void             *reset_placeholder; /* Call Reset through the signature below */
    kam_text_out_fn   output_string;
    void             *test_string;
    kam_text_query_fn query_mode;
    void             *set_mode;
    kam_text_attr_fn  set_attribute;
    kam_text_clear_fn clear_screen;
    kam_text_cursor_fn set_cursor;
    kam_text_show_fn  enable_cursor;
    const kam_text_mode_t *mode;
} kam_simple_text_out_t;

/* Forward: full definition follows below (needed by kam_system_table_t). */
typedef struct kam_boot_services kam_boot_services_t;

#define KAM_SCAN_ESC 0x17u

typedef struct kam_key {
    kam_u16 scan;
    kam_char16 unicode;
} kam_key_t;

struct kam_text_in;
typedef kam_status_t (*kam_read_key_fn)(struct kam_text_in *self,
                                        kam_key_t *key);

typedef struct kam_text_in {
    void *reset;
    kam_read_key_fn read_key;
    void *wait_for_key;
} kam_text_in_t;

/* SYSTEM_TABLE: minimal layout to reach ConsoleOut + BootServices.
 * Offsets follow the UEFI spec: Hdr is 24 bytes (not pointer-sized),
 * FirmwareRevision is 32-bit with 32-bit padding after it. */
typedef struct kam_system_table {
    kam_u8                  hdr[24]; /* Signature + Revision + Size + CRC + Reserved */
    kam_char16             *firmware_vendor;    /* offset 24 */
    kam_u32                 firmware_rev;        /* offset 32 */
    kam_u32                 _pad0;               /* offset 36 */
    kam_handle_t            console_in;          /* offset 40 */
    kam_text_in_t          *con_in;              /* offset 48 */
    kam_handle_t            console_out_handle;  /* offset 56 */
    kam_simple_text_out_t  *con_out;             /* offset 64 */
    kam_handle_t            stderr_handle;       /* offset 72 */
    void                   *con_err;             /* offset 80 */
    void                   *runtime;             /* offset 88 */
    kam_boot_services_t    *boot;               /* offset 96 */
    kam_usize               config_count;       /* offset 104 */
    const struct kam_config_table *config;      /* offset 112 */
} kam_system_table_t;

KAM_STATIC_ASSERT(sizeof(kam_system_table_t) == 120, system_table_size);

/* EFI_CONFIGURATION_TABLE. */
typedef struct kam_config_table {
    kam_guid_t guid;
    void *table;
} kam_config_table_t;

KAM_STATIC_ASSERT(sizeof(kam_config_table_t) == 24, config_table_size);

/* UEFI entry signature: efi_main(ImageHandle, SystemTable). */
typedef kam_status_t (*kam_efi_entry_t)(kam_handle_t, kam_system_table_t *);

/* EFI_MEMORY_DESCRIPTOR. Firmware may return a larger DescSize. */
typedef struct kam_mem_desc {
    kam_u32 type;
    kam_u32 _pad;
    kam_u64 phys;
    kam_u64 virt;
    kam_u64 pages;
    kam_u64 attr;
} kam_mem_desc_t;

KAM_STATIC_ASSERT(sizeof(kam_mem_desc_t) == 40, mem_desc_size);

/* Memory types we care about (EFI_MEMORY_TYPE). */
#define KAM_EFI_RESERVED 0u
#define KAM_EFI_LOADER_CODE 1u
#define KAM_EFI_LOADER_DATA 2u
#define KAM_EFI_BOOT_CODE 3u
#define KAM_EFI_BOOT_DATA 4u
#define KAM_EFI_CONVENTIONAL 7u

typedef kam_status_t (*kam_get_map_fn)(
    kam_usize *size, kam_mem_desc_t *map, kam_usize *key,
    kam_usize *desc_size, kam_u32 *desc_ver);
typedef kam_status_t (*kam_exit_bs_fn)(kam_handle_t image, kam_usize key);
typedef kam_status_t (*kam_alloc_pages_fn)(kam_u32 type, kam_u32 memtype,
                                            kam_usize pages, kam_u64 *addr);
typedef kam_status_t (*kam_free_pages_fn)(kam_u64 addr, kam_usize pages);
typedef kam_status_t (*kam_alloc_pool_fn)(kam_u32 memtype, kam_usize size,
                                           void **buf);
typedef kam_status_t (*kam_free_pool_fn)(void *buf);
typedef kam_status_t (*kam_handle_proto_fn)(kam_handle_t handle,
                                             const kam_guid_t *guid,
                                             void **iface);
typedef kam_status_t (*kam_stall_fn)(kam_usize microseconds);
typedef kam_status_t (*kam_watchdog_fn)(kam_usize seconds, kam_u64 code,
                                        kam_usize size, kam_char16 *data);
typedef kam_status_t (*kam_locate_proto_fn)(const kam_guid_t *guid,
                                             void *reg, void **iface);
typedef kam_status_t (*kam_locate_handles_fn)(kam_u32 search,
                                               const kam_guid_t *guid,
                                               void *key, kam_usize *n,
                                               kam_handle_t **buf);

#define KAM_BY_PROTOCOL 2u
typedef kam_status_t (*kam_load_image_fn)(kam_u8 policy, kam_handle_t parent,
                                           const void *path, void *src,
                                           kam_usize size, kam_handle_t *out);
typedef kam_status_t (*kam_start_image_fn)(kam_handle_t img,
                                            kam_usize *esize,
                                            kam_char16 **edata);

typedef kam_status_t (*kam_unload_image_fn)(kam_handle_t img);
typedef kam_status_t (*kam_install_proto_fn)(kam_handle_t *handle,
                                              const kam_guid_t *guid,
                                              kam_u32 type, void *iface);
typedef kam_status_t (*kam_uninstall_proto_fn)(kam_handle_t handle,
                                                const kam_guid_t *guid,
                                                void *iface);
typedef kam_status_t (*kam_locate_devpath_fn)(const kam_guid_t *guid,
                                               const void **path,
                                               kam_handle_t *handle);

typedef kam_status_t (*kam_connect_fn)(kam_handle_t controller,
                                        kam_handle_t *drivers,
                                        const void *remaining,
                                        kam_u8 recursive);

#define KAM_ALLOC_ANY 0u
#define KAM_ALLOC_ADDRESS 2u

/* Well-known protocol GUIDs. */
static const kam_guid_t KAM_GUID_LOADED_IMAGE = {
    0x5B1B31A1, 0x9562, 0x11D2,
    {0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}};
static const kam_guid_t KAM_GUID_TEXT_OUT = {
    0x387477C2, 0x69C7, 0x11D2,
    {0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}};
static const kam_guid_t KAM_GUID_SIMPLE_FS = {
    0x964E5B22, 0x6459, 0x11D2,
    {0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}};
static const kam_guid_t KAM_GUID_DEVPATH = {
    0x09576E91, 0x6D3F, 0x11D2,
    {0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}};
static const kam_guid_t KAM_GUID_FILE_INFO = {
    0x09576E92, 0x6D3F, 0x11D2,
    {0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}};

static const kam_guid_t KAM_GUID_ACPI20 = {
    0x8868E871, 0xE4F1, 0x11D3,
    {0xBC, 0x22, 0x00, 0x80, 0xC7, 0x3C, 0x88, 0x81}};

static const kam_guid_t KAM_GUID_LOAD_FILE2 = {
    0x4006C0C1, 0xFCB3, 0x403E,
    {0x99, 0x6D, 0x4A, 0x6C, 0x87, 0x24, 0xE0, 0x6D}};

/* EFI_LOADED_IMAGE_PROTOCOL up to LoadOptions: DeviceHandle at +24,
 * FilePath at +32, LoadOptionsSize at +48, LoadOptions at +56. */
typedef struct kam_loaded_image {
    kam_u32 rev;
    kam_u32 _pad;
    kam_handle_t parent;
    kam_system_table_t *systab;
    kam_handle_t dev_handle;
    void *filepath;
    void *reserved;
    kam_u32 load_options_size;
    kam_u32 _pad1;
    void *load_options;
} kam_loaded_image_t;

KAM_STATIC_ASSERT(sizeof(kam_loaded_image_t) == 64, loaded_image_size);

/* EFI_LOAD_FILE2_PROTOCOL. */
typedef struct kam_load_file2 kam_load_file2_t;
typedef kam_status_t (*kam_load_file_fn)(kam_load_file2_t *self,
                                         const void *path, kam_u8 boot_policy,
                                         kam_usize *size, void *buf);
struct kam_load_file2 {
    kam_load_file_fn load_file;
};

/* Device path node header, then the vendor media path on which Linux
 * looks for its initrd (LINUX_EFI_INITRD_MEDIA_GUID). */
typedef struct kam_devpath {
    kam_u8 type;
    kam_u8 subtype;
    kam_u8 len[2];
} kam_devpath_t;

typedef struct kam_initrd_path {
    kam_devpath_t vendor;
    kam_guid_t guid;
    kam_devpath_t end;
} kam_initrd_path_t;

KAM_STATIC_ASSERT(sizeof(kam_initrd_path_t) == 24, initrd_path_size);

#define KAM_INITRD_PATH_INIT                                               \
    {                                                                      \
        {4, 3, {20, 0}},                                                   \
            {0x5568E427,                                                   \
             0x68FC,                                                       \
             0x4F3D,                                                       \
             {0xAC, 0x74, 0xCA, 0x55, 0x52, 0x31, 0xCC, 0x68}},            \
        {                                                                  \
            0x7F, 0xFF, {4, 0}                                             \
        }                                                                  \
    }

typedef struct kam_fs_proto kam_fs_proto_t;
typedef struct kam_file_proto kam_file_proto_t;

typedef kam_status_t (*kam_open_volume_fn)(kam_fs_proto_t *self,
                                            kam_file_proto_t **root);
typedef kam_status_t (*kam_file_open_fn)(kam_file_proto_t *self,
                                          kam_file_proto_t **out,
                                          const kam_char16 *name,
                                          kam_u64 mode, kam_u64 attrs);
typedef kam_status_t (*kam_file_read_fn)(kam_file_proto_t *self,
                                          kam_usize *size, void *buf);
typedef kam_status_t (*kam_file_getinfo_fn)(kam_file_proto_t *self,
                                             const kam_guid_t *type,
                                             kam_usize *size, void *buf);
typedef kam_status_t (*kam_file_write_fn)(kam_file_proto_t *self,
                                           kam_usize *size, void *buf);
typedef kam_status_t (*kam_file_close_fn)(kam_file_proto_t *self);
typedef kam_status_t (*kam_file_del_fn)(kam_file_proto_t *self);
typedef kam_status_t (*kam_file_setpos_fn)(kam_file_proto_t *self,
                                            kam_u64 pos);
typedef kam_status_t (*kam_file_getpos_fn)(kam_file_proto_t *self,
                                            kam_u64 *pos);
typedef kam_status_t (*kam_file_setinfo_fn)(kam_file_proto_t *self,
                                             const kam_guid_t *type,
                                             kam_usize size, void *buf);

struct kam_fs_proto {
    kam_u64 rev;
    kam_open_volume_fn open_volume;
};

/* EFI_FILE_PROTOCOL with the methods we use typed. */
struct kam_file_proto {
    kam_u64 rev;              /* +0 */
    kam_file_open_fn open;    /* +8 */
    kam_file_close_fn close;  /* +16 */
    kam_file_del_fn del;      /* +24 */
    kam_file_read_fn read;    /* +32 */
    kam_file_write_fn write;  /* +40 */
    kam_file_getpos_fn getpos; /* +48 */
    kam_file_setpos_fn setpos; /* +56 */
    kam_file_getinfo_fn getinfo; /* +64 */
    kam_file_setinfo_fn setinfo; /* +72 */
    kam_file_close_fn flush;  /* +80 */
};

/* EFI_BLOCK_IO_PROTOCOL and its media description. */
typedef struct kam_block_media {
    kam_u32 id;
    kam_u8 removable;
    kam_u8 present;
    kam_u8 logical_partition;
    kam_u8 read_only;
    kam_u8 write_caching;
    kam_u8 _pad0[3];
    kam_u32 block_size;
    kam_u32 io_align;
    kam_u32 _pad1;
    kam_u64 last_block;
} kam_block_media_t;

KAM_STATIC_ASSERT(sizeof(kam_block_media_t) == 32, block_media_size);

typedef struct kam_block_io kam_block_io_t;
struct kam_block_io {
    kam_u64 rev;
    const kam_block_media_t *media;
    kam_status_t (*reset)(kam_block_io_t *self, kam_u8 extended);
    kam_status_t (*read_blocks)(kam_block_io_t *self, kam_u32 media,
                                kam_u64 lba, kam_usize size, void *buf);
    kam_status_t (*write_blocks)(kam_block_io_t *self, kam_u32 media,
                                 kam_u64 lba, kam_usize size,
                                 const void *buf);
    kam_status_t (*flush_blocks)(kam_block_io_t *self);
};

/* EFI_DISK_IO_PROTOCOL up to ReadDisk: byte addresses on the device. */
typedef struct kam_disk_io kam_disk_io_t;
struct kam_disk_io {
    kam_u64 rev;
    kam_status_t (*read_disk)(kam_disk_io_t *self, kam_u32 media,
                              kam_u64 offset, kam_usize size, void *buf);
};

static const kam_guid_t KAM_GUID_BLOCK_IO = {
    0x964E5B21, 0x6459, 0x11D2,
    {0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}};
static const kam_guid_t KAM_GUID_DISK_IO = {
    0xCE345171, 0xBA0B, 0x11D2,
    {0x8E, 0x4F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}};

#define KAM_EFI_FILE_MODE_READ 1u

/* EFI_FILE_INFO head: FileSize lives at +8. */
typedef struct kam_file_info {
    kam_u64 size;
    kam_u64 filesize;
} kam_file_info_t;

/* BOOT_SERVICES up to ExitBootServices. Field order follows the spec;
 * GetMemoryMap is at +56, ExitBootServices at +232. */
struct kam_boot_services {
    kam_u8 hdr[24];
    void *raise_tpl;        /* +24 */
    void *restore_tpl;      /* +32 */
    kam_alloc_pages_fn alloc_pages; /* +40 */
    kam_free_pages_fn free_pages; /* +48 */
    kam_get_map_fn get_map; /* +56 */
    kam_alloc_pool_fn alloc_pool;   /* +64 */
    kam_free_pool_fn free_pool; /* +72 */
    kam_status_t (*create_event)(kam_u32 type, kam_usize tpl,
                                 void (*notify)(void *event, void *ctx),
                                 void *ctx, void **event); /* +80 */
    void *set_timer;        /* +88 */
    void *wait_event;       /* +96 */
    void *signal_event;     /* +104 */
    kam_status_t (*close_event)(void *event); /* +112 */
    void *check_event;      /* +120 */
    kam_install_proto_fn install_proto; /* +128 */
    void *reinstall_proto;  /* +136 */
    kam_uninstall_proto_fn uninstall_proto; /* +144 */
    kam_handle_proto_fn handle_proto; /* +152 */
    void *reserved;         /* +160 */
    void *reg_notify;       /* +168 */
    void *locate_handle;    /* +176 */
    kam_locate_devpath_fn locate_devpath; /* +184 */
    void *install_cfg;      /* +192 */
    kam_load_image_fn load_image;   /* +200 */
    kam_start_image_fn start_image; /* +208 */
    void *exit;             /* +216 */
    kam_unload_image_fn unload_image; /* +224 */
    kam_exit_bs_fn exit_bs; /* +232 */
    void *getnextcount;     /* +240 */
    kam_stall_fn stall;     /* +248 */
    kam_watchdog_fn set_watchdog; /* +256 */
    kam_connect_fn connect; /* +264 */
    void *disconnect;       /* +272 */
    void *openproto;        /* +280 */
    void *closeproto;       /* +288 */
    void *openprotoinfo;    /* +296 */
    void *protosperhandle;  /* +304 */
    kam_locate_handles_fn locatehandlebuf; /* +312 */
    kam_locate_proto_fn locateproto; /* +320 */
};

KAM_STATIC_ASSERT(sizeof(kam_boot_services_t) == 328, boot_services_size);

/* GraphicsOutputProtocol GUID. */
static const kam_guid_t KAM_GUID_GOP = {
    0x9042A9DE, 0x23DC, 0x4A38,
    {0x96, 0xFB, 0x7A, 0xDE, 0xD0, 0x80, 0x51, 0x6A}};

/* EFI_GRAPHICS_OUTPUT_PROTOCOL head + mode layout (offsets per spec). */
typedef struct kam_gop_info {
    kam_u32 ver;
    kam_u32 w;
    kam_u32 h;
    kam_u32 fmt; /* 0 RGBR, 1 BGRR, 2 BitMask, 3 BltOnly */
    kam_u32 red_mask;
    kam_u32 green_mask;
    kam_u32 blue_mask;
    kam_u32 resv_mask;
    kam_u32 ppsl;
} kam_gop_info_t;

typedef struct kam_gop_mode {
    kam_u32 maxmode;  /* +0 */
    kam_u32 mode;     /* +4, no pad: +8 is already 8-aligned */
    kam_gop_info_t *info;     /* +8 */
    kam_usize info_size;      /* +16 */
    kam_u64 fb_base;          /* +24 */
    kam_usize fb_size;        /* +32 */
} kam_gop_mode_t;

KAM_STATIC_ASSERT(sizeof(kam_gop_mode_t) == 40, gop_mode_size);

typedef kam_status_t (*kam_gop_query_fn)(void *self, kam_u32 mode,
                                         kam_usize *size,
                                         kam_gop_info_t **info);
typedef kam_status_t (*kam_gop_set_fn)(void *self, kam_u32 mode);

typedef enum kam_gop_blt_op {
    KAM_BLT_FILL = 0,
    KAM_BLT_TO_SCREEN = 2
} kam_gop_blt_op_t;

/* pixels: 32 bits each, 0xRRGGBB. delta: bytes of a row, 0 = w pixels. */
typedef kam_status_t (*kam_gop_blt_fn)(void *self, kam_u32 *pixels,
                                       kam_gop_blt_op_t op, kam_usize from_x,
                                       kam_usize from_y, kam_usize x,
                                       kam_usize y, kam_usize w, kam_usize h,
                                       kam_usize delta);

typedef struct kam_gop {
    kam_gop_query_fn query;
    kam_gop_set_fn set_mode;
    kam_gop_blt_fn blt;
    kam_gop_mode_t *mode;
} kam_gop_t;

#endif
