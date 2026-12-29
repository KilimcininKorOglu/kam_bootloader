/* KAM volume scanner. Walks directories via FileProtocol reads in three
 * passes: KERNEL.ELF first, then every other *.EFI for chainloading,
 * then *.ISO probes. Freestanding, no alloc: fixed buffers, bounded
 * depth, bounded entries. */

#include "kam/scan.h"
#include "kam/devpath.h"
#include "kam/fs.h" /* kam_utf16 */
#include "kam/fsdriver.h"
#include "kam/menu.h"

#define KAM_SCAN_PASSES 3

#if defined(__aarch64__) || defined(_M_ARM64)
#define KAM_BLS_ARCH "aa64"
#else
#define KAM_BLS_ARCH "x64"
#endif

/* One EFI_FILE_INFO per directory level: a level keeps its buffer while
 * the levels below it are walked. */
static kam_u64 kam_scan_info[KAM_SCAN_DEPTH][KAM_INFO_BYTES / 8];

typedef struct kam_scan_job {
    kam_list_t *list;
    const kam_u8 *own_path;
    kam_handle_t own_dev;
    kam_handle_t dev;
    kam_u32 vol;
    int own;  /* the volume we were loaded from */
    int system; /* a volume with a whole Linux system on it, not an ESP */
    int pass;
} kam_scan_job_t;

static kam_char16 kam_up(kam_char16 c) {
    return (kam_char16)(c >= 'a' && c <= 'z' ? c - 32 : c);
}

/* ASCII tail match, case-insensitive. */
static int kam_tail_eq(const kam_char16 *name, const char *tail) {
    kam_usize nl = kam_strlen16(name);
    kam_usize tl = 0;
    kam_usize i;
    while (tail[tl])
        tl++;
    if (tl > nl)
        return 0;
    for (i = 0; i < tl; i++) {
        if (kam_up(name[nl - tl + i]) != (kam_char16)tail[i])
            return 0;
    }
    return 1;
}

/* The whole name, in any case. want is upper case. */
static int kam_path_is(const kam_char16 *name, const char *want) {
    kam_usize n = 0;
    while (want[n])
        n++;
    return kam_strlen16(name) == n && kam_tail_eq(name, want);
}

kam_status_t kam_fs_open_volume(kam_boot_services_t *bs, kam_handle_t dev,
                                kam_file_proto_t **root_out) {
    kam_fs_proto_t *fs = 0;
    kam_status_t s;

    s = bs->handle_proto(dev, &KAM_GUID_SIMPLE_FS, (void **)&fs);
    if (KAM_EFI_ERROR(s) || !fs || !fs->open_volume)
        return KAM_EFI_NOT_FOUND;
    return fs->open_volume(fs, root_out);
}

/* dst = prefix + '\' + name. 0 = it does not fit. */
static int kam_join(kam_char16 *dst, const kam_char16 *prefix,
                    const kam_char16 *name) {
    kam_usize pl = kam_strlen16(prefix);
    kam_usize nl = kam_strlen16(name);
    kam_usize i;
    if (pl + nl + 2 > KAM_PATH_CHARS)
        return 0;
    for (i = 0; i < pl; i++)
        dst[i] = prefix[i];
    dst[pl] = '\\';
    for (i = 0; i <= nl; i++)
        dst[pl + 1 + i] = name[i];
    return 1;
}

/* The key manager of shim, and its program that writes boot entries into
 * the firmware settings. Neither starts a system. */
static int kam_shim_helper(const kam_char16 *name) {
    return kam_path_is(name, "MMX64.EFI") || kam_path_is(name, "MMAA64.EFI") ||
           kam_path_is(name, "FBX64.EFI") || kam_path_is(name, "FBAA64.EFI");
}

/* A program for 32-bit firmware. KAM runs on 64-bit firmware only, which
 * does not start it. */
static int kam_other_width(const kam_char16 *name) {
    return kam_tail_eq(name, "IA32.EFI");
}

/* Which kind the current pass wants this file as. 0 = skip it. */
static int kam_scan_wants(const kam_scan_job_t *j, const kam_char16 *name,
                          kam_entry_kind_t *kind) {
    /* The whole name: OLDKERNEL.ELF must not become the default entry. */
    int kernel = kam_path_is(name, "KERNEL.ELF");
    int efi = kam_tail_eq(name, ".EFI");
    /* On our own volume the default loader is this program, or shim that
     * starts it. On another volume the default loader starts that system. */
    int self = kam_shim_helper(name) ||
               (j->own && (kam_tail_eq(name, "BOOTX64.EFI") ||
                           kam_tail_eq(name, "BOOTAA64.EFI")));
    switch (j->pass) {
    case 0:
        *kind = KAM_ENTRY_ELF;
        return kernel;
    case 1:
        *kind = KAM_ENTRY_EFI;
        return efi && !self && !kam_other_width(name);
    default:
        *kind = KAM_ENTRY_ISO;
        return kam_tail_eq(name, ".ISO");
    }
}

/* In the list already, or this program under another name: shim starts it
 * as GRUBX64.EFI. Volumes compare by device handle, because the vol tag
 * depends on the scan order. */
static int kam_scan_known(const kam_scan_job_t *j, const kam_char16 *path) {
    kam_usize i;
    if (j->own && j->own_path && kam_devpath_names(j->own_path, path))
        return 1;
    for (i = 0; i < j->list->count; i++) {
        const kam_entry_t *e = &j->list->entries[i];
        if (e->dev == j->dev && kam_path_eq(e->path, path))
            return 1;
    }
    return 0;
}

/* The shim next to this program starts this program again. */
static int kam_own_shim(const kam_scan_job_t *j, const kam_char16 *path,
                        const kam_char16 *name) {
    return j->own && j->own_path &&
           (kam_path_is(name, "SHIMX64.EFI") ||
            kam_path_is(name, "SHIMAA64.EFI")) &&
           kam_devpath_beside(j->own_path, path);
}

static const char *kam_scan_label(kam_list_t *l, const kam_char16 *name) {
    kam_u8 label[KAM_LABEL_CHARS];
    kam_usize i;
    for (i = 0; name[i] && i + 1 < KAM_LABEL_CHARS; i++)
        label[i] = (kam_u8)(name[i] < 128 ? name[i] : '?');
    return kam_list_text(l, label, i);
}

static void kam_scan_add(kam_scan_job_t *j, const kam_char16 *prefix,
                         const kam_char16 *name, kam_entry_kind_t kind) {
    kam_char16 full[KAM_PATH_CHARS];
    const kam_char16 *path;
    const char *label;
    kam_entry_t *e;
    if (!kam_join(full, prefix, name) || kam_scan_known(j, full) ||
        kam_own_shim(j, full, name))
        return;
    path = kam_list_path(j->list, full, kam_strlen16(full));
    label = kam_scan_label(j->list, name);
    e = path && label ? kam_list_add(j->list, kind) : 0;
    if (!e)
        return;
    e->path = path;
    e->label = label;
    e->dev = j->dev;
    e->vol = j->vol;
}

static void kam_walk(kam_scan_job_t *j, kam_file_proto_t *dir,
                     const kam_char16 *prefix, int depth);

/* A Linux system has far too many directories to walk through all of them:
 * there the boot files stand in the root and in \boot. */
static int kam_scan_enters(const kam_scan_job_t *j, const kam_char16 *name,
                           int depth) {
    if (name[0] == '.' && (name[1] == 0 || (name[1] == '.' && name[2] == 0)))
        return 0;
    if (j->system)
        return depth == 0 && kam_strlen16(name) == 4 &&
               kam_tail_eq(name, "BOOT");
    return depth + 1 < KAM_SCAN_DEPTH;
}

static void kam_walk_sub(kam_scan_job_t *j, kam_file_proto_t *dir,
                         const kam_char16 *prefix, const kam_char16 *name,
                         int depth) {
    kam_char16 path[KAM_PATH_CHARS];
    kam_file_proto_t *sub = 0;
    if (!kam_scan_enters(j, name, depth) || !kam_join(path, prefix, name))
        return;
    if (KAM_EFI_ERROR(dir->open(dir, &sub, name, KAM_EFI_FILE_MODE_READ, 0)))
        return;
    kam_walk(j, sub, path, depth + 1);
    sub->close(sub);
}

static void kam_walk(kam_scan_job_t *j, kam_file_proto_t *dir,
                     const kam_char16 *prefix, int depth) {
    kam_u8 *info = (kam_u8 *)kam_scan_info[depth];
    const kam_char16 *name = (const kam_char16 *)(info + KAM_INFO_NAME_OFF);
    const kam_u64 *attr = (const kam_u64 *)(info + KAM_INFO_ATTR_OFF);

    while (j->list->count < KAM_LIST_MAX) {
        kam_usize size = sizeof(kam_scan_info[depth]);
        kam_entry_kind_t kind;
        /* Each read returns one entry; size 0 marks the end. */
        if (KAM_EFI_ERROR(dir->read(dir, &size, info)) || size == 0)
            return;
        if (*attr & KAM_ATTR_DIR)
            kam_walk_sub(j, dir, prefix, name, depth);
        else if (kam_scan_wants(j, name, &kind))
            kam_scan_add(j, prefix, name, kind);
    }
}

/* One pass below a directory where a Linux system may be. */
static void kam_scan_below(kam_scan_job_t *j, kam_file_proto_t *root,
                           const char *system) {
    kam_char16 prefix[KAM_PATH_CHARS];
    kam_file_proto_t *dir = 0;
    kam_usize i;
    if (!kam_utf16(prefix, KAM_PATH_CHARS, system))
        return;
    for (i = 0; prefix[i]; i++) {
        if (prefix[i] == '/')
            prefix[i] = '\\';
    }
    if (i == 0) {
        if (!KAM_EFI_ERROR(root->setpos(root, 0)))
            kam_walk(j, root, prefix, 0);
        return;
    }
    if (KAM_EFI_ERROR(root->open(root, &dir, prefix, KAM_EFI_FILE_MODE_READ,
                                 0)))
        return;
    kam_walk(j, dir, prefix, 0);
    dir->close(dir);
}

static void kam_scan_files(kam_boot_services_t *bs, kam_scan_job_t *j,
                           kam_file_proto_t *root) {
    char system[KAM_PATH_CHARS];
    j->system = kam_fsdrv_owns(bs, j->dev);
    for (j->pass = 0; j->pass < KAM_SCAN_PASSES; j->pass++) {
        kam_u64 pos = 0;
        while (kam_fsdrv_system(bs, j->dev, &pos, system, sizeof(system)))
            kam_scan_below(j, root, system);
    }
}

static int kam_same_disk(kam_boot_services_t *bs, kam_handle_t a,
                         kam_handle_t b) {
    void *pa = 0, *pb = 0;
    return !KAM_EFI_ERROR(bs->handle_proto(a, &KAM_GUID_DEVPATH, &pa)) &&
           !KAM_EFI_ERROR(bs->handle_proto(b, &KAM_GUID_DEVPATH, &pb)) &&
           kam_devpath_same_disk((const kam_u8 *)pa, (const kam_u8 *)pb);
}

static void kam_scan_bls(kam_boot_services_t *bs, kam_scan_job_t *j,
                         kam_file_proto_t *root) {
    kam_bls_src_t src = {0};
    char system[KAM_PATH_CHARS];
    kam_u64 pos = 0;
    src.list = j->list;
    src.arch = KAM_BLS_ARCH;
    src.efi = 1;
    src.foreign = !j->own && !kam_same_disk(bs, j->own_dev, j->dev) &&
                  !kam_fsdrv_home(j->dev);
    src.dev = j->dev;
    src.volume = "";
    src.vol = j->vol;
    while (kam_fsdrv_system(bs, j->dev, &pos, system, sizeof(system)))
        kam_bls_volume(root, system, &src);
}

typedef void (*kam_scan_fn)(kam_boot_services_t *bs, kam_scan_job_t *j,
                            kam_file_proto_t *root);

static void kam_scan_vol(kam_boot_services_t *bs, kam_scan_job_t *j,
                         kam_scan_fn fn) {
    kam_file_proto_t *root = 0;
    if (KAM_EFI_ERROR(kam_fs_open_volume(bs, j->dev, &root)) || !root)
        return;
    fn(bs, j, root);
    root->close(root);
    j->vol++;
}

/* Our own volume first so entry numbers stay stable. */
static void kam_scan_vols(kam_boot_services_t *bs, kam_scan_job_t *j,
                          const kam_handle_t *handles, kam_usize n,
                          kam_scan_fn fn) {
    kam_usize i;
    j->vol = 0;
    j->dev = j->own_dev;
    j->own = 1;
    kam_scan_vol(bs, j, fn);
    j->own = 0;
    for (i = 0; i < n; i++) {
        j->dev = handles[i];
        if (j->dev != j->own_dev)
            kam_scan_vol(bs, j, fn);
    }
}

void kam_scan_all(kam_boot_services_t *bs, kam_handle_t own_dev,
                  const kam_u8 *own_path, kam_list_t *list) {
    kam_scan_job_t j;
    kam_handle_t *handles = 0;
    kam_usize n = 0, first = list->count;

    j.list = list;
    j.own_path = own_path;
    j.own_dev = own_dev;
    if (KAM_EFI_ERROR(bs->locatehandlebuf(KAM_BY_PROTOCOL,
                                          &KAM_GUID_SIMPLE_FS, 0, &n,
                                          &handles)))
        n = 0;
    kam_scan_vols(bs, &j, handles, n, kam_scan_bls);
    kam_bls_sort(list, first);
    kam_scan_vols(bs, &j, handles, n, kam_scan_files);
    kam_bls_foreign_last(list, first);
    if (n > 0)
        bs->free_pool(handles);
}
