/* KAM file system driver: SimpleFileSystem on top of src/core/fs.c. */

#include "kam/fsdriver.h"
#include "kam/btrfs.h"
#include "kam/entries.h" /* kam_strlen16 */
#include "kam/devpath.h"
#include "kam/fs.h"
#include "kam/lvm.h"
#include "kam/part.h"
#include "kam/scan.h" /* KAM_INFO_BYTES */
#include "kam/unlock.h"

#define KAM_DRV_CHUNK 0x4000u /* sectors in one firmware call: 8MB */
#define KAM_FILE_NAME 256u    /* 16-bit units with the terminator */
#define KAM_INFO_HEAD 80u     /* EFI_FILE_INFO before the name */
#define KAM_FILE_READ_ONLY 0x01u
#define KAM_FILE_DIRECTORY 0x10u
#define KAM_LV_NODE (20u + KAM_LVM_ID) /* device path node, bytes */

typedef struct kam_drv_disk {
    kam_handle_t dev;
    kam_disk_io_t *io;
    kam_u32 media;
} kam_drv_disk_t;

/* The protocol comes first: the firmware hands its pointer back. */
typedef struct kam_volume {
    kam_fs_proto_t proto;
    struct kam_volume *next;
    kam_boot_services_t *bs;
    kam_handle_t dev;
    kam_u8 *devpath; /* of a logical volume or an ISO: its own handle */
    kam_file_proto_t *file; /* the ISO */
    kam_drv_disk_t disk;
    kam_lv_t lv;
    kam_blk_t blk;
    kam_fs_t fs;
    kam_dirent_t item; /* directory listing */
    kam_char16 path[KAM_FS_PATH]; /* work space of kam_full_path */
} kam_volume_t;

typedef struct kam_file {
    kam_file_proto_t proto;
    kam_volume_t *vol;
    kam_node_t node;
    kam_u64 pos; /* of a directory: what kam_fs_next wants */
    kam_char16 path[KAM_FS_PATH]; /* from the root, may hold ".." */
} kam_file_t;

static kam_volume_t *kam_volumes;
static kam_pvs_t kam_pvs;
static kam_drv_disk_t kam_pv_disks[KAM_PVS_MAX];
static kam_drv_disk_t kam_bt_disks[KAM_BTRFS_DEVS];

/* The encrypted disks. They stay when the driver is installed again. */
typedef struct kam_crypt {
    kam_drv_disk_t disk;
    kam_luks_t luks;
} kam_crypt_t;

static kam_crypt_t kam_crypts[KAM_CRYPTS_MAX];
static kam_u32 kam_crypt_count;
static void *kam_guard_event;

static kam_status_t kam_drv_status(kam_fs_status_t s) {
    switch (s) {
    case KAM_FS_OK:
        return KAM_EFI_SUCCESS;
    case KAM_FS_MISSING:
        return KAM_EFI_NOT_FOUND;
    case KAM_FS_UNSUPPORTED:
        return KAM_EFI_UNSUPPORTED;
    default:
        return KAM_EFI_DEVICE_ERROR;
    }
}

/* DiskIo takes byte addresses, so the sector size of the disk is free. */
static int kam_drv_read(void *ctx, kam_u64 lba, kam_u32 count, kam_u8 *buf) {
    const kam_drv_disk_t *d = (const kam_drv_disk_t *)ctx;
    while (count > 0) {
        kam_u32 now = count > KAM_DRV_CHUNK ? KAM_DRV_CHUNK : count;
        if (KAM_EFI_ERROR(d->io->read_disk(d->io, d->media, lba * KAM_SECTOR,
                                           (kam_usize)now * KAM_SECTOR, buf)))
            return 1;
        buf += (kam_usize)now * KAM_SECTOR;
        lba += now;
        count -= now;
    }
    return 0;
}

/* ---------------- file ---------------- */

static kam_status_t kam_f_open(kam_file_proto_t *self, kam_file_proto_t **out,
                               const kam_char16 *name, kam_u64 mode,
                               kam_u64 attrs);

static kam_status_t kam_f_close(kam_file_proto_t *self) {
    kam_boot_services_t *bs = ((kam_file_t *)self)->vol->bs;
    return bs->free_pool(self);
}

static kam_status_t kam_f_del(kam_file_proto_t *self) {
    kam_f_close(self);
    return KAM_EFI_WARN_DELETE_FAILURE;
}

static kam_status_t kam_f_write(kam_file_proto_t *self, kam_usize *size,
                                void *buf) {
    (void)self;
    (void)size;
    (void)buf;
    return KAM_EFI_WRITE_PROTECTED;
}

static kam_status_t kam_f_setinfo(kam_file_proto_t *self,
                                  const kam_guid_t *type, kam_usize size,
                                  void *buf) {
    (void)self;
    (void)type;
    (void)size;
    (void)buf;
    return KAM_EFI_WRITE_PROTECTED;
}

static kam_status_t kam_f_flush(kam_file_proto_t *self) {
    (void)self;
    return KAM_EFI_WRITE_PROTECTED;
}

/* The last part of path. */
static const kam_char16 *kam_base_name(const kam_char16 *path) {
    const kam_char16 *base = path;
    for (; *path; path++) {
        if (*path == '\\' || *path == '/')
            base = path + 1;
    }
    return base;
}

/* EFI_FILE_INFO with its name. Too small a buffer gets the size it needs. */
static kam_status_t kam_fill_info(const kam_node_t *n, const kam_char16 *name,
                                  kam_usize *size, void *buf) {
    kam_usize need = KAM_INFO_HEAD + (kam_strlen16(name) + 1) * 2;
    kam_u64 *head = (kam_u64 *)buf;
    kam_u8 *text = (kam_u8 *)buf + KAM_INFO_HEAD;
    kam_usize i;
    if (*size < need || !buf) {
        *size = need;
        return KAM_EFI_BUFFER_TOO_SMALL;
    }
    for (i = 0; i < KAM_INFO_HEAD / 8; i++)
        head[i] = 0; /* no times */
    head[0] = need;
    head[1] = n->type == KAM_NODE_DIR ? 0 : n->size;
    head[2] = head[1];
    head[9] = KAM_FILE_READ_ONLY |
              (n->type == KAM_NODE_DIR ? KAM_FILE_DIRECTORY : 0);
    for (i = 0; i < (need - KAM_INFO_HEAD) / 2; i++) {
        text[i * 2] = (kam_u8)name[i];
        text[i * 2 + 1] = (kam_u8)(name[i] >> 8);
    }
    *size = need;
    return KAM_EFI_SUCCESS;
}

/* v->path = name as seen from the directory dir. 0 = too long. */
static int kam_full_path(kam_volume_t *v, const kam_char16 *dir,
                         const kam_char16 *name) {
    kam_usize n = 0, i;
    if (name[0] != '\\' && name[0] != '/') {
        for (; dir[n]; n++)
            v->path[n] = dir[n];
        v->path[n++] = '\\';
    }
    for (i = 0; name[i]; i++) {
        if (n + 1 >= KAM_FS_PATH)
            return 0;
        v->path[n++] = name[i];
    }
    v->path[n] = 0;
    return 1;
}

/* A link shows as what it leads to. 0 = nothing that can be opened. */
static int kam_dir_item(kam_file_t *f, kam_char16 *name) {
    kam_volume_t *v = f->vol;
    kam_node_t *n = &v->item.node;
    if (!kam_utf16(name, KAM_FILE_NAME, v->item.name))
        return 0;
    if (n->type == KAM_NODE_LINK &&
        (!kam_full_path(v, f->path, name) ||
         kam_fs_find(&v->fs, v->path, n) != KAM_FS_OK))
        return 0;
    return n->type == KAM_NODE_FILE || n->type == KAM_NODE_DIR;
}

/* One entry per call, size 0 at the end. */
static kam_status_t kam_dir_read(kam_file_t *f, kam_usize *size, void *buf) {
    kam_volume_t *v = f->vol;
    kam_char16 name[KAM_FILE_NAME];
    kam_u64 pos = f->pos;
    kam_fs_status_t s;
    kam_status_t r;
    do {
        s = kam_fs_next(&v->fs, &f->node, &pos, &v->item);
    } while (s == KAM_FS_OK && !kam_dir_item(f, name));
    if (s == KAM_FS_MISSING) {
        *size = 0;
        return KAM_EFI_SUCCESS;
    }
    if (s != KAM_FS_OK)
        return kam_drv_status(s);
    r = kam_fill_info(&v->item.node, name, size, buf);
    if (!KAM_EFI_ERROR(r)) /* a caller with a small buffer asks again */
        f->pos = pos;
    return r;
}

static kam_status_t kam_f_read(kam_file_proto_t *self, kam_usize *size,
                               void *buf) {
    kam_file_t *f = (kam_file_t *)self;
    kam_fs_status_t s;
    if (f->node.type == KAM_NODE_DIR)
        return kam_dir_read(f, size, buf);
    if (f->pos > f->node.size)
        return KAM_EFI_DEVICE_ERROR;
    if (*size > f->node.size - f->pos)
        *size = (kam_usize)(f->node.size - f->pos);
    s = kam_fs_read(&f->vol->fs, &f->node, f->pos, buf, *size);
    if (s == KAM_FS_OK)
        f->pos += *size;
    return kam_drv_status(s);
}

static kam_status_t kam_f_getpos(kam_file_proto_t *self, kam_u64 *pos) {
    const kam_file_t *f = (const kam_file_t *)self;
    if (f->node.type == KAM_NODE_DIR)
        return KAM_EFI_UNSUPPORTED;
    *pos = f->pos;
    return KAM_EFI_SUCCESS;
}

/* All ones means the end of the file. A directory only goes to its start. */
static kam_status_t kam_f_setpos(kam_file_proto_t *self, kam_u64 pos) {
    kam_file_t *f = (kam_file_t *)self;
    if (f->node.type == KAM_NODE_DIR && pos != 0)
        return KAM_EFI_UNSUPPORTED;
    f->pos = pos == ~(kam_u64)0 ? f->node.size : pos;
    return KAM_EFI_SUCCESS;
}

static kam_status_t kam_f_getinfo(kam_file_proto_t *self,
                                  const kam_guid_t *type, kam_usize *size,
                                  void *buf) {
    const kam_file_t *f = (const kam_file_t *)self;
    if (!kam_guid_eq(type, &KAM_GUID_FILE_INFO))
        return KAM_EFI_UNSUPPORTED;
    return kam_fill_info(&f->node, kam_base_name(f->path), size, buf);
}

static kam_status_t kam_new_file(kam_volume_t *v, const kam_node_t *node,
                                 const kam_char16 *path,
                                 kam_file_proto_t **out) {
    static const kam_file_proto_t proto = {
        0x10000,      kam_f_open,   kam_f_close,   kam_f_del,     kam_f_read,
        kam_f_write,  kam_f_getpos, kam_f_setpos,  kam_f_getinfo,
        kam_f_setinfo, kam_f_flush};
    kam_file_t *f = 0;
    kam_usize i = 0;
    kam_status_t s =
        v->bs->alloc_pool(KAM_EFI_LOADER_DATA, sizeof(*f), (void **)&f);
    if (KAM_EFI_ERROR(s))
        return s;
    f->proto = proto;
    f->vol = v;
    f->node = *node;
    f->pos = 0;
    do {
        f->path[i] = path[i];
    } while (path[i++]);
    *out = &f->proto;
    return KAM_EFI_SUCCESS;
}

static kam_status_t kam_f_open(kam_file_proto_t *self, kam_file_proto_t **out,
                               const kam_char16 *name, kam_u64 mode,
                               kam_u64 attrs) {
    kam_file_t *dir = (kam_file_t *)self;
    kam_node_t node;
    kam_fs_status_t s;
    (void)attrs;
    if (mode != KAM_EFI_FILE_MODE_READ)
        return KAM_EFI_WRITE_PROTECTED;
    if (!kam_full_path(dir->vol, dir->path, name))
        return KAM_EFI_NOT_FOUND;
    s = kam_fs_find(&dir->vol->fs, dir->vol->path, &node);
    if (s != KAM_FS_OK)
        return kam_drv_status(s);
    if (node.type != KAM_NODE_FILE && node.type != KAM_NODE_DIR)
        return KAM_EFI_NOT_FOUND;
    return kam_new_file(dir->vol, &node, dir->vol->path, out);
}

static kam_status_t kam_v_open(kam_fs_proto_t *self, kam_file_proto_t **root) {
    static const kam_char16 empty[1] = {0};
    kam_volume_t *v = (kam_volume_t *)self;
    return kam_new_file(v, &v->fs.root, empty, root);
}

/* ---------------- volumes ---------------- */

/* A disk with partitions is no volume, whatever its first sectors held
 * before somebody partitioned it. */
static int kam_has_partitions(kam_volume_t *v) {
    kam_parts_t parts;
    kam_part_t p;
    return kam_parts_open(&parts, &v->blk) && kam_parts_next(&parts, &p);
}

/* v->blk = dev. 0 = it is no disk, or one with partitions. */
static int kam_open_raw(kam_boot_services_t *bs, kam_handle_t dev,
                        kam_volume_t *v) {
    kam_block_io_t *bio = 0;
    const kam_block_media_t *m;
    if (KAM_EFI_ERROR(
            bs->handle_proto(dev, &KAM_GUID_BLOCK_IO, (void **)&bio)) ||
        KAM_EFI_ERROR(
            bs->handle_proto(dev, &KAM_GUID_DISK_IO, (void **)&v->disk.io)))
        return 0;
    m = bio->media;
    if (!m->present || m->block_size < KAM_SECTOR ||
        m->block_size % KAM_SECTOR != 0 ||
        m->last_block >= (~(kam_u64)0) / m->block_size)
        return 0;
    v->bs = bs;
    v->dev = dev;
    v->devpath = 0;
    v->file = 0;
    v->disk.dev = dev;
    v->disk.media = m->id;
    kam_blk_init(&v->blk, kam_drv_read, &v->disk, 0,
                 (m->last_block + 1) * (m->block_size / KAM_SECTOR));
    return m->logical_partition || !kam_has_partitions(v);
}

/* The entry of an encrypted disk, a new one when it is not known yet. */
static kam_crypt_t *kam_find_crypt(kam_volume_t *v) {
    static kam_luks_t l;
    kam_crypt_t *c;
    kam_u32 i;
    if (!kam_luks_probe(&l, &v->blk))
        return 0;
    for (i = 0; i < kam_crypt_count; i++) {
        if (kam_crypts[i].disk.dev == v->dev)
            return &kam_crypts[i];
    }
    if (kam_crypt_count == KAM_CRYPTS_MAX)
        return 0;
    c = &kam_crypts[kam_crypt_count++];
    c->disk = v->disk;
    c->luks = l;
    c->luks.ctx = &c->disk;
    return c;
}

/* v gets the disk dev. When that is encrypted and open, v reads what is
 * inside. */
static int kam_open_dev(kam_boot_services_t *bs, kam_handle_t dev,
                        kam_volume_t *v) {
    kam_crypt_t *c;
    if (!kam_open_raw(bs, dev, v))
        return 0;
    c = kam_find_crypt(v);
    if (c && c->luks.open)
        kam_luks_blk(&v->blk, &c->luks);
    return 1;
}

/* What reads the disk of v after v is gone. */
static void *kam_keep_disk(const kam_volume_t *v, kam_drv_disk_t *slot) {
    *slot = v->disk;
    return v->blk.ctx == &v->disk ? slot : v->blk.ctx;
}

/* Read the file system of dev into v. 1 = KAM can read it. */
static int kam_mount_dev(kam_boot_services_t *bs, kam_handle_t dev,
                         kam_volume_t *v) {
    return kam_open_dev(bs, dev, v) &&
           kam_fs_mount(&v->fs, &v->blk) == KAM_FS_OK;
}

static int kam_has_fs(kam_boot_services_t *bs, kam_handle_t dev) {
    void *fs = 0;
    return !KAM_EFI_ERROR(bs->handle_proto(dev, &KAM_GUID_SIMPLE_FS, &fs));
}

/* 1 = v belongs to the firmware's list now. */
static int kam_publish(kam_volume_t *v) {
    v->proto.rev = 0x10000;
    v->proto.open_volume = kam_v_open;
    if (KAM_EFI_ERROR(v->bs->install_proto(&v->dev, &KAM_GUID_SIMPLE_FS, 0,
                                           &v->proto)))
        return 0;
    v->next = kam_volumes;
    kam_volumes = v;
    return 1;
}

/* Firmware that boots fast connects its drivers to the boot disk alone.
 * Without them another disk shows neither DiskIo nor partitions. */
static void kam_connect_disks(kam_boot_services_t *bs) {
    kam_handle_t *devs = 0;
    kam_usize n = 0, i;
    if (KAM_EFI_ERROR(bs->locatehandlebuf(KAM_BY_PROTOCOL, &KAM_GUID_BLOCK_IO,
                                          0, &n, &devs)))
        return;
    for (i = 0; i < n; i++) {
        void *io = 0;
        if (KAM_EFI_ERROR(bs->handle_proto(devs[i], &KAM_GUID_DISK_IO, &io)))
            bs->connect(devs[i], 0, 0, 1);
    }
    bs->free_pool(devs);
}

/* A disk without a file system may belong to logical volumes. */
static void kam_add_pv(kam_volume_t *v) {
    kam_u32 n = kam_pvs.count;
    if (kam_pv_add(&kam_pvs, &v->blk))
        kam_pvs.pv[n].ctx = kam_keep_disk(v, &kam_pv_disks[n]);
}

/* The path of a volume with its own handle: the device it lies on, then one
 * node of n bytes. LoadImage finds the volume by it, and the scan sees which
 * disk it is on. */
static int kam_make_path(kam_volume_t *v, kam_handle_t below,
                         const kam_u8 *node, kam_usize n) {
    static const kam_u8 end[4] = {0x7F, 0xFF, 4, 0};
    const kam_u8 *base = 0;
    kam_usize len, i;
    if (KAM_EFI_ERROR(v->bs->handle_proto(below, &KAM_GUID_DEVPATH,
                                          (void **)&base)) ||
        !base)
        return 0;
    len = kam_devpath_len(base);
    if (len == 0 ||
        KAM_EFI_ERROR(v->bs->alloc_pool(KAM_EFI_LOADER_DATA,
                                        len + n + sizeof(end),
                                        (void **)&v->devpath)))
        return 0;
    for (i = 0; i < len; i++)
        v->devpath[i] = base[i];
    for (i = 0; i < n; i++)
        v->devpath[len + i] = node[i];
    for (i = 0; i < sizeof(end); i++)
        v->devpath[len + n + i] = end[i];
    return 1;
}

/* A media node of the kind "vendor-defined", with the ID of the volume. */
static int kam_lv_path(kam_volume_t *v) {
    static const kam_u8 head[20] = {
        4,    3,    KAM_LV_NODE, 0,
        0x4B, 0x41, 0x4D, 0x4C, 0x56, 0x4D, 0x4E, 0x4F,
        0x9C, 0x41, 0x7E, 0x02, 0x5D, 0x3B, 0xA6, 0x18};
    kam_u8 node[KAM_LV_NODE];
    kam_usize i;
    for (i = 0; i < sizeof(head); i++)
        node[i] = head[i];
    for (i = 0; i < KAM_LVM_ID; i++)
        node[sizeof(head) + i] = (kam_u8)v->lv.id[i];
    return kam_make_path(v, kam_pv_disks[v->lv.seg[0].pv[0]].dev, node,
                         sizeof(node));
}

/* v has its path. 1 = it belongs to the firmware's list now. */
static int kam_publish_own(kam_volume_t *v) {
    v->dev = 0;
    if (!KAM_EFI_ERROR(v->bs->install_proto(&v->dev, &KAM_GUID_DEVPATH, 0,
                                            v->devpath))) {
        if (kam_publish(v))
            return 1;
        v->bs->uninstall_proto(v->dev, &KAM_GUID_DEVPATH, v->devpath);
    }
    v->bs->free_pool(v->devpath);
    return 0;
}

/* The logical volumes of a group. */
static void kam_add_lvs(kam_boot_services_t *bs, kam_u32 pv) {
    kam_volume_t *v = 0;
    kam_lv_status_t s = KAM_LV_OK;
    kam_u32 i;
    for (i = 0; s != KAM_LV_END; i++) {
        if (!v && KAM_EFI_ERROR(bs->alloc_pool(KAM_EFI_LOADER_DATA, sizeof(*v),
                                               (void **)&v)))
            return;
        s = kam_lv_get(&kam_pvs, pv, i, &v->blk, &v->lv);
        if (s != KAM_LV_OK)
            continue;
        v->bs = bs;
        v->file = 0;
        kam_lv_blk(&v->blk, &v->lv);
        if (kam_fs_mount(&v->fs, &v->blk) == KAM_FS_OK && kam_lv_path(v) &&
            kam_publish_own(v))
            v = 0;
    }
    bs->free_pool(v);
}

/* 1 = v belongs to the firmware's list now. */
static int kam_add_dev(kam_boot_services_t *bs, kam_handle_t dev,
                       kam_volume_t *v) {
    if (!kam_open_dev(bs, dev, v))
        return 0;
    if (kam_fs_mount(&v->fs, &v->blk) == KAM_FS_OK)
        return kam_publish(v);
    kam_add_pv(v);
    return 0;
}

/* The members of volumes on several disks have to be known before the first
 * one is mounted. v is work memory. */
static void kam_find_members(kam_boot_services_t *bs, const kam_handle_t *devs,
                             kam_usize n, kam_volume_t *v) {
    kam_usize i, found = 0;
    kam_btrfs_reset();
    for (i = 0; i < n; i++) {
        if (kam_has_fs(bs, devs[i]) || !kam_open_dev(bs, devs[i], v) ||
            !kam_btrfs_add(&v->blk))
            continue;
        kam_btrfs_last()->ctx = kam_keep_disk(v, &kam_bt_disks[found]);
        found++;
    }
}

void kam_fsdrv_install(kam_boot_services_t *bs) {
    kam_handle_t *devs = 0;
    kam_volume_t *v = 0; /* a volume that no device took yet */
    kam_usize n = 0, i;
    kam_pvs.count = 0;
    kam_connect_disks(bs);
    if (KAM_EFI_ERROR(bs->locatehandlebuf(KAM_BY_PROTOCOL, &KAM_GUID_BLOCK_IO,
                                          0, &n, &devs)))
        return;
    if (!KAM_EFI_ERROR(bs->alloc_pool(KAM_EFI_LOADER_DATA, sizeof(*v),
                                      (void **)&v)))
        kam_find_members(bs, devs, n, v);
    for (i = 0; i < n; i++) {
        if (kam_has_fs(bs, devs[i]))
            continue;
        if (!v && KAM_EFI_ERROR(bs->alloc_pool(KAM_EFI_LOADER_DATA, sizeof(*v),
                                               (void **)&v)))
            break;
        if (kam_add_dev(bs, devs[i], v))
            v = 0;
    }
    if (v)
        bs->free_pool(v);
    bs->free_pool(devs);
    for (i = 0; i < kam_pvs.count; i++)
        kam_add_lvs(bs, (kam_u32)i);
}

static void kam_drop_first(kam_boot_services_t *bs) {
    kam_volume_t *v = kam_volumes;
    kam_volumes = v->next;
    if (KAM_EFI_ERROR(
            bs->uninstall_proto(v->dev, &KAM_GUID_SIMPLE_FS, &v->proto)))
        return;
    if (v->devpath && !KAM_EFI_ERROR(bs->uninstall_proto(
                          v->dev, &KAM_GUID_DEVPATH, v->devpath)))
        bs->free_pool(v->devpath);
    if (v->file)
        v->file->close(v->file);
    bs->free_pool(v);
}

/* The newest one first: an ISO goes before the volume it lies on. */
void kam_fsdrv_remove(kam_boot_services_t *bs) {
    while (kam_volumes)
        kam_drop_first(bs);
}

/* ---------------- encrypted disks ---------------- */

#define KAM_EVT_EXIT_BOOT 0x201u
#define KAM_TPL_CALLBACK 8u

kam_luks_t *kam_fsdrv_crypt(kam_u32 number) {
    return number < kam_crypt_count ? &kam_crypts[number].luks : 0;
}

void kam_fsdrv_wipe(void) {
    kam_u32 i;
    for (i = 0; i < kam_crypt_count; i++)
        kam_luks_close(&kam_crypts[i].luks);
}

static void kam_on_exit(void *event, void *ctx) {
    (void)event;
    (void)ctx;
    kam_fsdrv_wipe();
}

int kam_fsdrv_guard(kam_boot_services_t *bs) {
    return kam_guard_event ||
           !KAM_EFI_ERROR(bs->create_event(KAM_EVT_EXIT_BOOT, KAM_TPL_CALLBACK,
                                           kam_on_exit, 0, &kam_guard_event));
}

void kam_fsdrv_unguard(kam_boot_services_t *bs) {
    kam_fsdrv_wipe();
    if (kam_guard_event)
        bs->close_event(kam_guard_event);
    kam_guard_event = 0;
}

int kam_fsdrv_owns(kam_boot_services_t *bs, kam_handle_t dev) {
    kam_fs_proto_t *fs = 0;
    return !KAM_EFI_ERROR(
               bs->handle_proto(dev, &KAM_GUID_SIMPLE_FS, (void **)&fs)) &&
           fs->open_volume == kam_v_open;
}

int kam_fsdrv_windows(kam_boot_services_t *bs, kam_handle_t dev) {
    static kam_volume_t own;
    const kam_volume_t *v = kam_volumes;
    while (v && v->dev != dev)
        v = v->next;
    if (!v) { /* some firmware reads NTFS by itself */
        if (!kam_mount_dev(bs, dev, &own))
            return 0;
        v = &own;
    }
    /* Neither encrypted nor a logical volume, NTFS or exFAT. */
    return !v->devpath && v->blk.ctx == &v->disk && v->fs.fold &&
           v->fs.type[0] != 'f';
}

/* The disk below v, of a logical volume the one where it starts. */
static kam_handle_t kam_disk_of(const kam_volume_t *v) {
    return v->devpath ? kam_pv_disks[v->lv.seg[0].pv[0]].dev : v->disk.dev;
}

int kam_fsdrv_home(kam_handle_t dev) {
    const kam_volume_t *v = kam_volumes;
    kam_u32 i;
    while (v && v->dev != dev)
        v = v->next;
    for (i = 0; v && i < kam_crypt_count; i++) {
        if (kam_crypts[i].disk.dev == kam_disk_of(v))
            return kam_crypts[i].luks.home;
    }
    return 0;
}

int kam_fsdrv_system(kam_boot_services_t *bs, kam_handle_t dev, kam_u64 *pos,
                     char *path, kam_usize cap) {
    kam_volume_t *v = kam_volumes;
    if (!kam_fsdrv_owns(bs, dev)) {
        path[0] = 0;
        return (*pos)++ == 0;
    }
    while (v && v->dev != dev)
        v = v->next;
    return v && kam_fs_system(&v->fs, pos, path, cap) == KAM_FS_OK;
}

/* The volume of this driver with that name. */
static kam_handle_t kam_find_own(const char *want) {
    const kam_volume_t *v;
    for (v = kam_volumes; v; v = v->next) {
        if (kam_fs_is(&v->fs, want))
            return v->dev;
    }
    return 0;
}

/* FAT volumes have the firmware's driver, which does not tell their UUID:
 * read each file system here. */
kam_handle_t kam_fsdrv_find(kam_boot_services_t *bs, const char *want) {
    kam_handle_t *devs = 0, hit = kam_find_own(want);
    kam_volume_t *v = 0;
    kam_usize n = 0, i;
    if (hit)
        return hit;
    if (KAM_EFI_ERROR(bs->locatehandlebuf(KAM_BY_PROTOCOL, &KAM_GUID_SIMPLE_FS,
                                          0, &n, &devs)))
        return 0;
    if (!KAM_EFI_ERROR(bs->alloc_pool(KAM_EFI_LOADER_DATA, sizeof(*v),
                                      (void **)&v))) {
        for (i = 0; i < n && !hit; i++) {
            if (kam_mount_dev(bs, devs[i], v) && kam_fs_is(&v->fs, want))
                hit = devs[i];
        }
        bs->free_pool(v);
    }
    bs->free_pool(devs);
    return hit;
}

/* ---------------- ISO files ---------------- */

int kam_file_sectors(void *ctx, kam_u64 lba, kam_u32 count, kam_u8 *buf) {
    kam_file_proto_t *f = (kam_file_proto_t *)ctx;
    if (KAM_EFI_ERROR(f->setpos(f, lba * KAM_SECTOR)))
        return 1;
    while (count > 0) {
        kam_u32 now = count > KAM_DRV_CHUNK ? KAM_DRV_CHUNK : count;
        kam_usize n = (kam_usize)now * KAM_SECTOR;
        if (KAM_EFI_ERROR(f->read(f, &n, buf)) ||
            n != (kam_usize)now * KAM_SECTOR)
            return 1;
        buf += n;
        count -= now;
    }
    return 0;
}

kam_u64 kam_file_bytes(kam_file_proto_t *f) {
    static kam_u64 buf[KAM_INFO_BYTES / 8];
    kam_file_info_t *info = (kam_file_info_t *)buf;
    kam_usize size = sizeof(buf);
    return KAM_EFI_ERROR(f->getinfo(f, &KAM_GUID_FILE_INFO, &size, info))
               ? 0
               : info->filesize;
}

static int kam_iso_publish(kam_volume_t *v, kam_handle_t host) {
    static const kam_u8 node[20] = {
        4,    3,    20,   0, /* media, vendor-defined */
        0x4B, 0x41, 0x4D, 0x49, 0x53, 0x4F, 0x4E, 0x4F,
        0x8E, 0x15, 0x2B, 0x63, 0x90, 0xD4, 0x7C, 0x51};
    kam_blk_init(&v->blk, kam_file_sectors, v->file, 0,
                 kam_file_bytes(v->file) / KAM_SECTOR);
    return kam_iso9660_mount(&v->fs, &v->blk) == KAM_FS_OK &&
           kam_make_path(v, host, node, sizeof(node)) && kam_publish_own(v);
}

kam_fs_t *kam_fsdrv_iso(kam_boot_services_t *bs, kam_handle_t host,
                        kam_file_proto_t *f, kam_handle_t *dev) {
    kam_volume_t *v = 0;
    if (!KAM_EFI_ERROR(bs->alloc_pool(KAM_EFI_LOADER_DATA, sizeof(*v),
                                      (void **)&v))) {
        v->bs = bs;
        v->file = f;
        if (kam_iso_publish(v, host)) {
            *dev = v->dev;
            return &v->fs;
        }
        bs->free_pool(v);
    }
    f->close(f);
    return 0;
}

void kam_fsdrv_iso_close(kam_boot_services_t *bs) {
    if (kam_volumes && kam_volumes->file)
        kam_drop_first(bs);
}

const char *kam_fsdrv_place(kam_boot_services_t *bs, kam_handle_t dev,
                            const kam_char16 *path, kam_iso_host_t *h) {
    kam_volume_t *v = kam_volumes;
    const char *why;
    while (v && v->dev != dev)
        v = v->next;
    if (v)
        return kam_iso_place(&v->fs, path, h);
    /* The firmware reads it, but does not tell the UUID. */
    if (KAM_EFI_ERROR(bs->alloc_pool(KAM_EFI_LOADER_DATA, sizeof(*v),
                                     (void **)&v)))
        return "KAM: out of memory";
    why = kam_iso_place(kam_mount_dev(bs, dev, v) ? &v->fs : 0, path, h);
    bs->free_pool(v);
    return why;
}
