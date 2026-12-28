/* KAM file system check on the host.
 *
 * fscheck IMAGE                 list every file with its SHA-256
 * fscheck IMAGE find PATH       follow one path, print what is there
 * fscheck IMAGE fuzz SEED RUNS  damage the metadata at random and walk the
 *                               image again: it may fail, but it must end
 *                               and stay inside of its buffers
 *
 * Built with AddressSanitizer. tests/test_fs.py compares the output with
 * the files that went into the image. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kam/fs.h"
#include "kam/sha256.h"

#define DEPTH_MAX 12
#define READ_MAX (4u << 20) /* bytes per file while fuzzing */

typedef struct image {
    kam_u8 *data;
    kam_u64 sectors;
} image_t;

static kam_blk_t blk;
static kam_fs_t fs;
static int quiet;
static long budget; /* files that a damaged image may still show */

static int image_read(void *ctx, kam_u64 lba, kam_u32 count, kam_u8 *buf) {
    const image_t *m = (const image_t *)ctx;
    if (lba > m->sectors || count > m->sectors - lba) {
        printf("FAIL: read outside of the disk\n");
        exit(3);
    }
    memcpy(buf, m->data + lba * 512, (size_t)count * 512);
    return 0;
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

static void show(const char *path, const kam_node_t *n, int depth) {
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
    s = kam_fs_find(&fs, NULL, wide, &n);
    if (s != KAM_FS_OK)
        printf("status %d\n", (int)s);
    else
        show(path, &n, DEPTH_MAX);
}

static kam_u64 seed;

static kam_u64 random64(void) {
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return seed;
}

/* Damage between 1 and 8 places, mostly where the file system keeps its
 * metadata: a place that is not zero. Returns how many bytes changed. */
static int damage(kam_u8 *data, kam_u64 bytes, kam_u64 *at, kam_u8 *old) {
    int n = 1 + (int)(random64() % 8), i;
    for (i = 0; i < n; i++) {
        int tries;
        for (tries = 0; tries < 64; tries++) {
            at[i] = random64() % bytes;
            if (data[at[i]])
                break;
        }
        old[i] = data[at[i]];
        data[at[i]] = random64() % 4 == 0 ? 0xFF : (kam_u8)random64();
    }
    return n;
}

static void fuzz(image_t *m, long runs) {
    long r, mounted = 0;
    quiet = 1;
    for (r = 0; r < runs; r++) {
        kam_u64 at[8];
        kam_u8 old[8];
        int n = damage(m->data, m->sectors * 512, at, old);
        budget = 2000;
        kam_blk_init(&blk, image_read, m, 0, m->sectors);
        if (kam_fs_mount(&fs, &blk) == KAM_FS_OK) {
            mounted++;
            walk("", &fs.root, 0);
        }
        while (n-- > 0)
            m->data[at[n]] = old[n];
    }
    printf("fuzz: %ld runs, %ld mounted\n", runs, mounted);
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

int main(int argc, char **argv) {
    image_t m;
    kam_fs_status_t s;
    if (argc < 2)
        die("usage: fscheck IMAGE [find PATH | fuzz SEED RUNS]");
    m = load(argv[1]);
    if (argc == 5 && strcmp(argv[2], "fuzz") == 0) {
        seed = strtoull(argv[3], NULL, 0) | 1;
        fuzz(&m, strtol(argv[4], NULL, 0));
        free(m.data);
        return 0;
    }
    kam_blk_init(&blk, image_read, &m, 0, m.sectors);
    s = kam_fs_mount(&fs, &blk);
    if (s != KAM_FS_OK) {
        printf("mount %d\n", (int)s);
        free(m.data);
        return 1;
    }
    printf("mount %s uuid=%s label=%s\n", fs.type, fs.uuid, fs.label);
    if (argc == 4 && strcmp(argv[2], "find") == 0)
        find(argv[3]);
    else
        walk("", &fs.root, 0);
    free(m.data);
    return 0;
}
