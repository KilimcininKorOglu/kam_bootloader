/* KAM file system driver: SimpleFileSystem on top of src/core/fs.c. */

#include "kam/fsdriver.h"
#include "kam/entries.h" /* kam_strlen16 */
#include "kam/fs.h"
#include "kam/part.h"

#define KAM_DRV_CHUNK 0x4000u /* sectors in one firmware call: 8MB */
#define KAM_FILE_NAME 256u    /* 16-bit units with the terminator */
#define KAM_INFO_HEAD 80u     /* EFI_FILE_INFO before the name */
#define KAM_FILE_READ_ONLY 0x01u
#define KAM_FILE_DIRECTORY 0x10u

/* The protocol comes first: the firmware hands its pointer back. */
typedef struct kam_volume {
    kam_fs_proto_t proto;
    struct kam_volume *next;
    kam_boot_services_t *bs;
    kam_handle_t dev;
    kam_disk_io_t *io;
    kam_u32 media;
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
    const kam_volume_t *v = (const kam_volume_t *)ctx;
    while (count > 0) {
        kam_u32 now = count > KAM_DRV_CHUNK ? KAM_DRV_CHUNK : count;
        if (KAM_EFI_ERROR(v->io->read_disk(v->io, v->media, lba * KAM_SECTOR,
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

/* Read the file system of dev into v. 1 = KAM can read it. */
static int kam_mount_dev(kam_boot_services_t *bs, kam_handle_t dev,
                         kam_volume_t *v) {
    kam_block_io_t *bio = 0;
    const kam_block_media_t *m;
    if (KAM_EFI_ERROR(
            bs->handle_proto(dev, &KAM_GUID_BLOCK_IO, (void **)&bio)) ||
        KAM_EFI_ERROR(
            bs->handle_proto(dev, &KAM_GUID_DISK_IO, (void **)&v->io)))
        return 0;
    m = bio->media;
    if (!m->present || m->block_size < KAM_SECTOR ||
        m->block_size % KAM_SECTOR != 0 ||
        m->last_block >= (~(kam_u64)0) / m->block_size)
        return 0;
    v->bs = bs;
    v->dev = dev;
    v->media = m->id;
    kam_blk_init(&v->blk, kam_drv_read, v, 0,
                 (m->last_block + 1) * (m->block_size / KAM_SECTOR));
    if (!m->logical_partition && kam_has_partitions(v))
        return 0;
    return kam_fs_mount(&v->fs, &v->blk) == KAM_FS_OK;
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

void kam_fsdrv_install(kam_boot_services_t *bs) {
    kam_handle_t *devs = 0;
    kam_volume_t *v = 0; /* a volume that no device took yet */
    kam_usize n = 0, i;
    kam_connect_disks(bs);
    if (KAM_EFI_ERROR(bs->locatehandlebuf(KAM_BY_PROTOCOL, &KAM_GUID_BLOCK_IO,
                                          0, &n, &devs)))
        return;
    for (i = 0; i < n; i++) {
        if (kam_has_fs(bs, devs[i]))
            continue;
        if (!v && KAM_EFI_ERROR(bs->alloc_pool(KAM_EFI_LOADER_DATA, sizeof(*v),
                                               (void **)&v)))
            break;
        if (kam_mount_dev(bs, devs[i], v) && kam_publish(v))
            v = 0;
    }
    if (v)
        bs->free_pool(v);
    bs->free_pool(devs);
}

void kam_fsdrv_remove(kam_boot_services_t *bs) {
    while (kam_volumes) {
        kam_volume_t *v = kam_volumes;
        kam_volumes = v->next;
        if (!KAM_EFI_ERROR(bs->uninstall_proto(v->dev, &KAM_GUID_SIMPLE_FS,
                                               &v->proto)))
            bs->free_pool(v);
    }
}

int kam_fsdrv_owns(kam_boot_services_t *bs, kam_handle_t dev) {
    kam_fs_proto_t *fs = 0;
    return !KAM_EFI_ERROR(
               bs->handle_proto(dev, &KAM_GUID_SIMPLE_FS, (void **)&fs)) &&
           fs->open_volume == kam_v_open;
}

/* FAT volumes have the firmware's driver, which does not tell their UUID:
 * read each file system here. */
kam_handle_t kam_fsdrv_find(kam_boot_services_t *bs, const char *want) {
    kam_handle_t *devs = 0, hit = 0;
    kam_volume_t *v = 0;
    kam_usize n = 0, i;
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
