/* KAM file system check on the host.
 *
 * fscheck IMAGE                 list every file with its SHA-256
 * fscheck IMAGE find PATH       follow one path, print what is there
 * fscheck IMAGE where PATH      the sector with the first bytes of a file,
 *                               for a write in place
 * fscheck IMAGE fuzz SEED RUNS  damage the metadata at random and walk the
 *                               image again: it may fail, but it must end
 *                               and stay inside of its buffers
 * fscheck IMAGE systems         where a Linux system may be on the volume
 * fscheck DISK btrfs            the files of every btrfs volume on the
 *                               partitions of a disk
 * fscheck DISK lvm              the files of every logical volume on the
 *                               partitions of a disk
 * fscheck DISK lvmfuzz SEED RUNS  the same with a damaged description of
 *                               the volumes, with right checksums
 * fscheck DISK luks PASS        open an encrypted disk, then the files of the
 *                               volume or of the logical volumes on it
 * fscheck DISK luksread PASS SEED RUNS  read parts of it at random places
 * fscheck DISK luksfuzz PASS SEED RUNS  the same as lvmfuzz for its header
 *
 * Built with AddressSanitizer. tests/test_fs.py compares the output with
 * the files that went into the image. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kam/btrfs.h"
#include "kam/fs.h"
#include "kam/luks.h"
#include "kam/lvm.h"
#include "kam/part.h"
#include "kam/sha256.h"
#include "kam/udf.h"

#define DEPTH_MAX 12
#define READ_MAX (4u << 20) /* bytes per file while fuzzing */

typedef struct image {
    kam_u8 *data;
    kam_u64 sectors;
    kam_u8 *meta; /* 1 = the walk without file content read this sector */
    kam_u64 *list; /* the numbers of those sectors */
    kam_u64 listed;
} image_t;

#define PATHS_MAX 256
static char *paths[PATHS_MAX]; /* found by the first walk */
static int path_count;

static kam_blk_t blk;
static kam_fs_t fs;
static int quiet;
static int learning; /* the first walk of a fuzz run: names, no content */
static long budget; /* files that a damaged image may still show */

static int image_read(void *ctx, kam_u64 lba, kam_u32 count, kam_u8 *buf) {
    const image_t *m = (const image_t *)ctx;
    if (lba > m->sectors || count > m->sectors - lba) {
        printf("FAIL: read outside of the disk\n");
        exit(3);
    }
    if (learning)
        memset(m->meta + lba, 1, count);
    memcpy(buf, m->data + lba * 512, (size_t)count * 512);
    return 0;
}

/* An ISO image is no volume for the loader, so it is asked for by itself.
 * One with both file systems shows its UDF files. */
static kam_fs_status_t mount_any(void) {
    kam_fs_status_t s = kam_fs_mount(&fs, &blk);
    if (s == KAM_FS_MISSING)
        s = kam_udf_mount(&fs, &blk);
    return s == KAM_FS_MISSING ? kam_iso9660_mount(&fs, &blk) : s;
}

static void die(const char *what) {
    printf("FAIL: %s\n", what);
    exit(2);
}

static void show_file(const char *path, const kam_node_t *n) {
    kam_u8 sum[32], *buf;
    kam_u64 size = quiet && n->size > READ_MAX ? READ_MAX : n->size;
    kam_fs_status_t s;
    int i;
    if (learning) /* the last byte: its block map is metadata too */
        size = 0;
    if (learning && n->size)
        s = kam_fs_read(&fs, n, n->size - 1, &sum[0], 1);
    buf = malloc(size ? size : 1);
    if (!buf)
        die("out of memory");
    s = kam_fs_read(&fs, n, 0, buf, size);
    if (!quiet) {
        kam_sha256_once(buf, size, sum);
        printf("F %s %llu ", path, n->size);
        for (i = 0; i < 32; i++)
            printf("%02x", sum[i]);
        printf(" %d\n", (int)s);
    }
    free(buf);
}

static void show_link(const char *path, const kam_node_t *n) {
    char target[KAM_FS_PATH];
    if (n->size >= sizeof(target))
        return;
    if (kam_fs_read(&fs, n, 0, target, n->size) != KAM_FS_OK)
        return;
    target[n->size] = 0;
    if (!quiet)
        printf("L %s %s\n", path, target);
}

static void walk(const char *path, const kam_node_t *dir, int depth);

static void learn(const char *path) {
    if (path_count < PATHS_MAX) {
        paths[path_count] = strdup(path);
        if (!paths[path_count++])
            die("out of memory");
    }
}

static void show(const char *path, const kam_node_t *n, int depth) {
    if (learning)
        learn(path);
    switch (n->type) {
    case KAM_NODE_FILE:
        show_file(path, n);
        break;
    case KAM_NODE_LINK:
        show_link(path, n);
        break;
    case KAM_NODE_DIR:
        if (!quiet)
            printf("D %s\n", path);
        if (depth < DEPTH_MAX)
            walk(path, n, depth + 1);
        break;
    default:
        if (!quiet)
            printf("? %s\n", path);
    }
}

static void walk(const char *path, const kam_node_t *dir, int depth) {
    kam_dirent_t *d = malloc(sizeof(*d));
    kam_u64 pos = 0;
    kam_fs_status_t s;
    if (!d)
        die("out of memory");
    while ((s = kam_fs_next(&fs, dir, &pos, d)) == KAM_FS_OK) {
        size_t n = strlen(path) + strlen(d->name) + 2;
        char *sub = malloc(n);
        if (!sub)
            die("out of memory");
        snprintf(sub, n, "%s/%s", path, d->name);
        if (!quiet || budget-- > 0)
            show(sub, &d->node, depth);
        free(sub);
    }
    if (!quiet && s != KAM_FS_MISSING)
        printf("! %s %d\n", path, (int)s);
    free(d);
}

static void find(const char *path) {
    kam_char16 wide[KAM_FS_PATH];
    kam_node_t n;
    kam_fs_status_t s;
    if (!kam_utf16(wide, KAM_FS_PATH, path))
        die("path too long");
    s = kam_fs_find(&fs, wide, &n);
    if (s == KAM_FS_OK)
        show(path, &n, DEPTH_MAX);
    else if (!quiet)
        printf("status %d\n", (int)s);
}

/* The sector must lie inside of the disk, also on a damaged one. */
static void where(const image_t *m, const char *path) {
    kam_char16 wide[KAM_FS_PATH];
    kam_u64 lba = 0;
    kam_node_t n;
    kam_fs_status_t s;
    if (!kam_utf16(wide, KAM_FS_PATH, path))
        die("path too long");
    s = kam_fs_find(&fs, wide, &n);
    if (s == KAM_FS_OK)
        s = kam_fs_where(&fs, &n, 0, &lba);
    if (s == KAM_FS_OK && lba >= m->sectors)
        die("a write would go outside of the disk");
    if (!quiet && s == KAM_FS_OK)
        printf("sector %llu\n", lba);
    else if (!quiet)
        printf("status %d\n", (int)s);
}

static kam_u64 seed;

static kam_u64 random64(void) {
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return seed;
}

/* Damage between 1 and 8 places in the metadata, mostly bytes that are not
 * zero. Returns how many bytes changed. */
static int damage(const image_t *m, kam_u64 *at, kam_u8 *old) {
    int n = 1 + (int)(random64() % 8), i;
    for (i = 0; i < n; i++) {
        int tries;
        for (tries = 0; tries < 64; tries++) {
            at[i] = m->list[random64() % m->listed] * 512 + random64() % 512;
            if (m->data[at[i]])
                break;
        }
        old[i] = m->data[at[i]];
        m->data[at[i]] = random64() % 4 == 0 ? 0xFF : (kam_u8)random64();
    }
    return n;
}

/* Walk the healthy image: which sectors hold metadata, and which paths
 * there are. */
static void learn_image(image_t *m) {
    kam_u64 i;
    m->meta = calloc(m->sectors, 1);
    m->list = malloc((size_t)m->sectors * sizeof(*m->list));
    if (!m->meta || !m->list)
        die("out of memory");
    quiet = 1;
    learning = 1;
    budget = 2000;
    kam_blk_init(&blk, image_read, m, 0, m->sectors);
    if (mount_any() != KAM_FS_OK)
        die("the healthy image does not mount");
    walk("", &fs.root, 0);
    learning = 0;
    m->listed = 0;
    for (i = 0; i < m->sectors; i++) {
        if (m->meta[i])
            m->list[m->listed++] = i;
    }
    if (path_count == 0)
        die("the healthy image is empty");
}

static void fuzz(image_t *m, long runs) {
    long r, mounted = 0;
    learn_image(m);
    for (r = 0; r < runs; r++) {
        kam_u64 at[8];
        kam_u8 old[8];
        int n = damage(m, at, old);
        budget = 2000;
        kam_blk_init(&blk, image_read, m, 0, m->sectors);
        if (mount_any() == KAM_FS_OK) {
            mounted++;
            find(paths[random64() % (kam_u64)path_count]);
            where(m, paths[random64() % (kam_u64)path_count]);
            walk("", &fs.root, 0);
        }
        while (n-- > 0)
            m->data[at[n]] = old[n];
    }
    printf("fuzz: %ld runs, %ld mounted, %llu metadata sectors\n", runs,
           mounted, m->listed);
    while (path_count > 0)
        free(paths[--path_count]);
    free(m->meta);
    free(m->list);
}

/* ---------------- logical volumes ---------------- */

static kam_pvs_t pvs;
static kam_lv_t lv;

static void find_pvs(image_t *m) {
    static kam_blk_t disk;
    kam_parts_t parts;
    kam_part_t p;
    kam_blk_init(&disk, image_read, m, 0, m->sectors);
    if (!kam_parts_open(&parts, &disk))
        die("the disk has no partitions");
    pvs.count = 0;
    while (kam_parts_next(&parts, &p)) {
        kam_blk_init(&blk, image_read, m, p.start, p.count);
        kam_pv_add(&pvs, &blk);
    }
}

/* Every volume of the group of one physical volume. Returns how many. */
static int show_group(const image_t *m, kam_u32 pv) {
    kam_lv_status_t s;
    kam_u32 i;
    int shown = 0;
    for (i = 0; (s = kam_lv_get(&pvs, pv, i, &blk, &lv)) != KAM_LV_END; i++) {
        if (s != KAM_LV_OK) {
            if (!quiet)
                printf("skipped\n");
            continue;
        }
        shown++;
        kam_lv_blk(&blk, &lv);
        if (kam_fs_mount(&fs, &blk) != KAM_FS_OK)
            continue;
        if (!quiet)
            printf("mount %s uuid=%s segments=%u\n", fs.type, fs.uuid,
                   lv.segs);
        where(m, "/vmlinuz");
        walk("", &fs.root, 0);
    }
    return shown;
}

static int show_groups(const image_t *m) {
    int shown = 0;
    kam_u32 i;
    for (i = 0; i < pvs.count; i++)
        shown += show_group(m, i);
    return shown;
}

static void put32(kam_u8 *p, kam_u32 v) {
    int i;
    for (i = 0; i < 4; i++)
        p[i] = (kam_u8)(v >> i * 8);
}

/* A character of the text, which goes round in its area. */
static kam_u8 *text_at(const image_t *m, const kam_pv_t *pv, kam_u64 n) {
    kam_u64 at = pv->text + n;
    if (at >= pv->area_bytes)
        at -= pv->area_bytes - 512;
    return m->data + pv->start * 512 + pv->area + at;
}

static void sign_text(const image_t *m, const kam_pv_t *pv) {
    kam_u8 *head = m->data + pv->start * 512 + pv->area;
    kam_u32 crc = KAM_LVM_CRC_START;
    kam_u64 i;
    for (i = 0; i < pv->text_bytes; i++)
        crc = kam_lvm_crc(crc, text_at(m, pv, i), 1);
    put32(head + 56, crc);
    put32(head, kam_lvm_crc(KAM_LVM_CRC_START, head + 4, 508));
}

/* One byte of the text, or of the header of the area. */
static void damage_text(const image_t *m, const kam_pv_t *pv) {
    static const char chars[] = "0123456789{}[]=\"#, \n";
    if (random64() % 8 == 0)
        m->data[pv->start * 512 + pv->area + 24 + random64() % 40] =
            (kam_u8)random64();
    else
        *text_at(m, pv, random64() % pv->text_bytes) =
            (kam_u8)chars[random64() % (sizeof(chars) - 1)];
}

static void fuzz_lvm(image_t *m, long runs) {
    kam_u8 *healthy = malloc((size_t)m->sectors * 512);
    kam_pvs_t known;
    long r, seen = 0;
    if (!healthy)
        die("out of memory");
    memcpy(healthy, m->data, (size_t)m->sectors * 512);
    find_pvs(m);
    known = pvs;
    quiet = 1;
    for (r = 0; r < runs; r++) {
        kam_u32 i;
        int n = 1 + (int)(random64() % 4);
        for (i = 0; i < known.count; i++) {
            const kam_pv_t *pv = &known.pv[i];
            int k;
            for (k = 0; k < n; k++)
                damage_text(m, pv);
            sign_text(m, pv);
        }
        budget = 100;
        find_pvs(m);
        seen += show_groups(m);
        for (i = 0; i < known.count; i++) {
            kam_u64 at = known.pv[i].start * 512 + known.pv[i].area;
            memcpy(m->data + at, healthy + at, known.pv[i].area_bytes);
        }
    }
    printf("lvmfuzz: %ld runs, %ld volumes\n", runs, seen);
    free(healthy);
}

static int run_lvm(image_t *m, int argc, char **argv) {
    if (argc == 5) {
        seed = strtoull(argv[3], NULL, 0) | 1;
        fuzz_lvm(m, strtol(argv[4], NULL, 0));
        return 0;
    }
    find_pvs(m);
    printf("physical volumes %u\n", pvs.count);
    return show_groups(m) == 0;
}

/* ---------------- btrfs ---------------- */

static void systems(void) {
    char path[64];
    kam_u64 pos = 0;
    while (kam_fs_system(&fs, &pos, path, sizeof(path)) == KAM_FS_OK)
        printf("system \"%s\"\n", path);
}

/* Two rounds over the partitions, as in the loader. */
static int run_btrfs(image_t *m) {
    static kam_blk_t disk;
    kam_parts_t parts;
    kam_part_t p;
    int round, shown = 0;
    kam_btrfs_reset();
    kam_blk_init(&disk, image_read, m, 0, m->sectors);
    for (round = 0; round < 2; round++) {
        if (!kam_parts_open(&parts, &disk))
            die("the disk has no partitions");
        while (kam_parts_next(&parts, &p)) {
            kam_blk_init(&blk, image_read, m, p.start, p.count);
            if (round == 0) {
                kam_btrfs_add(&blk);
            } else if (kam_fs_mount(&fs, &blk) == KAM_FS_OK) {
                printf("mount %s uuid=%s\n", fs.type, fs.uuid);
                walk("", &fs.root, 0);
                shown++;
            }
        }
    }
    return shown == 0;
}

/* ---------------- encrypted disks ---------------- */

#define MEM_MAX (64u << 20) /* a larger demand finds no memory */

static kam_luks_t luks;
static kam_u64 mem_used;

static void *mem_get(void *ctx, kam_u64 bytes) {
    void *p = bytes > MEM_MAX ? 0 : malloc((size_t)bytes);
    (void)ctx;
    if (p)
        mem_used += bytes;
    return p;
}

static void mem_put(void *ctx, void *at, kam_u64 bytes) {
    (void)ctx;
    mem_used -= bytes;
    free(at);
}

static const kam_mem_t mem = {mem_get, mem_put, 0};

static kam_luks_status_t open_luks(image_t *m, const char *pass) {
    kam_luks_status_t s;
    kam_blk_init(&blk, image_read, m, 0, m->sectors);
    if (!kam_luks_probe(&luks, &blk))
        die("no encrypted disk");
    s = kam_luks_unlock(&luks, (const kam_u8 *)pass, strlen(pass), &mem);
    if (mem_used != 0)
        die("memory was not given back");
    if (s == KAM_LUKS_OK)
        kam_luks_blk(&blk, &luks);
    return s;
}

static int run_luks(image_t *m, const char *pass) {
    kam_luks_status_t s = open_luks(m, pass);
    printf("luks%u uuid=%s label=%s: %s\n", luks.version, luks.uuid,
           luks.label, kam_luks_text(s));
    if (s != KAM_LUKS_OK)
        return 1;
    pvs.count = 0;
    if (kam_pv_add(&pvs, &blk)) {
        show_groups(m);
    } else if (kam_fs_mount(&fs, &blk) == KAM_FS_OK) {
        printf("mount %s uuid=%s\n", fs.type, fs.uuid);
        where(m, "/vmlinuz");
        walk("", &fs.root, 0);
    }
    kam_luks_close(&luks);
    if (blk.read(blk.ctx, 0, 1, luks.part) == 0)
        die("a closed disk still reads");
    return 0;
}

/* Reads of any place and length give what one read of all of it gives. */
static void read_luks(image_t *m, const char *pass, long runs) {
    kam_u8 *all, *part;
    if (open_luks(m, pass) != KAM_LUKS_OK)
        die("the disk does not open");
    all = malloc((size_t)luks.sectors * 512);
    part = malloc((size_t)luks.sectors * 512);
    if (!all || !part || blk.read(blk.ctx, 0, (kam_u32)luks.sectors, all))
        die("the disk does not read");
    while (runs-- > 0) {
        kam_u64 at = random64() % luks.sectors;
        kam_u32 n = (kam_u32)(random64() % 40);
        int failed = blk.read(blk.ctx, at, n, part);
        if (failed != (n > luks.sectors - at) ||
            (!failed && memcmp(part, all + at * 512, n * 512)))
            die("a part reads differently");
    }
    printf("luksread: %llu sectors in units of %u\n", luks.sectors,
           luks.unit);
    free(all);
    free(part);
}

/* Damage the text of LUKS2 in both copies and sign it, or any byte of the
 * header of LUKS1. */
static void damage_luks(image_t *m) {
    static const char chars[] = "0123456789{}[]:\",\\ abkAz=-";
    kam_u8 *h = m->data;
    kam_u64 size = kam_be64(h + 8), text = strlen((char *)h + 4096);
    if (luks.version == 1) {
        h[8 + random64() % 584] = (kam_u8)random64();
        return;
    }
    if (random64() % 8 == 0)
        h[4096 + random64() % text] = (kam_u8)random64();
    else
        h[4096 + random64() % text] =
            (kam_u8)chars[random64() % (sizeof(chars) - 1)];
    memset(h + 448, 0, 64);
    kam_sha256_once(h, size, h + 448);
    h[size] = 0; /* the second copy does not count */
}

static void fuzz_luks(image_t *m, const char *pass, long runs) {
    kam_u64 bytes = 1u << 16;
    kam_u8 *healthy = malloc(bytes);
    long r, opened = 0;
    if (!healthy)
        die("out of memory");
    memcpy(healthy, m->data, bytes);
    quiet = 1;
    for (r = 0; r < runs; r++) {
        int n = 1 + (int)(random64() % 3);
        luks.version = kam_be16(m->data + 6);
        while (n-- > 0)
            damage_luks(m);
        budget = 100;
        if (open_luks(m, pass) == KAM_LUKS_OK) {
            opened++;
            if (kam_fs_mount(&fs, &blk) == KAM_FS_OK)
                walk("", &fs.root, 0);
        }
        memcpy(m->data, healthy, bytes);
    }
    printf("luksfuzz: %ld runs, %ld opened\n", runs, opened);
    free(healthy);
}

static int run_crypt(image_t *m, int argc, char **argv) {
    if (argc == 4)
        return run_luks(m, argv[3]);
    if (argc != 6)
        die("luks needs a passphrase");
    seed = strtoull(argv[4], NULL, 0) | 1;
    if (strcmp(argv[2], "luksread") == 0)
        read_luks(m, argv[3], strtol(argv[5], NULL, 0));
    else
        fuzz_luks(m, argv[3], strtol(argv[5], NULL, 0));
    return 0;
}

static image_t load(const char *path) {
    image_t m;
    long size = 0;
    FILE *f = fopen(path, "rb");
    if (!f || fseek(f, 0, SEEK_END) || (size = ftell(f)) < 0 ||
        fseek(f, 0, SEEK_SET))
        die("cannot open the image");
    m.sectors = (kam_u64)size / 512;
    m.data = malloc((size_t)size);
    if (!m.data || fread(m.data, 1, (size_t)size, f) != (size_t)size)
        die("cannot read the image");
    if (fclose(f))
        die("cannot close the image");
    return m;
}

static int run_volume(image_t *m, int argc, char **argv) {
    kam_fs_status_t s;
    kam_blk_init(&blk, image_read, m, 0, m->sectors);
    s = mount_any();
    if (s != KAM_FS_OK) {
        printf("mount %d\n", (int)s);
        return 1;
    }
    printf("mount %s uuid=%s label=%s\n", fs.type, fs.uuid, fs.label);
    if (argc == 4 && strcmp(argv[2], "find") == 0)
        find(argv[3]);
    else if (argc == 4 && strcmp(argv[2], "where") == 0)
        where(m, argv[3]);
    else if (argc == 3 && strcmp(argv[2], "systems") == 0)
        systems();
    else
        walk("", &fs.root, 0);
    return 0;
}

int main(int argc, char **argv) {
    image_t m;
    int s;
    if (argc < 2)
        die("usage: fscheck IMAGE [find PATH | where PATH | fuzz SEED RUNS]");
    m = load(argv[1]);
    if (argc > 2 && strncmp(argv[2], "lvm", 3) == 0) {
        int failed = run_lvm(&m, argc, argv);
        free(m.data);
        return failed;
    }
    if (argc > 2 && strncmp(argv[2], "luks", 4) == 0) {
        s = run_crypt(&m, argc, argv);
        free(m.data);
        return s;
    }
    if (argc == 3 && strcmp(argv[2], "btrfs") == 0) {
        s = run_btrfs(&m);
        free(m.data);
        return s;
    }
    if (argc == 5 && strcmp(argv[2], "fuzz") == 0) {
        seed = strtoull(argv[3], NULL, 0) | 1;
        fuzz(&m, strtol(argv[4], NULL, 0));
        free(m.data);
        return 0;
    }
    s = run_volume(&m, argc, argv);
    free(m.data);
    return s;
}
