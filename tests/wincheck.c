/* KAM check of the changes to a setup disc of Windows, on the host.
 *
 * wincheck ISO PROGRAM PATH OUT     show the disc as the loader does. OUT gets
 *                                   sources/boot.wim, OUT.iso all of the disc
 * wincheck ISO PROGRAM fuzz SEED RUNS  damage what this reads: it may fail,
 *                                   but it must end and stay in its buffers
 * wincheck WIM unpack OFFSET BYTES SIZE  unpack pieces of LZX that follow
 *                                   each other as in a WIM, print the SHA-256
 *
 * Built with AddressSanitizer. Used by tests/test_winiso.py. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kam/lzx.h"
#include "kam/sha256.h"
#include "kam/udf.h"
#include "kam/winiso.h"

#define BLOCKS_MAX 16

typedef struct bytes {
    kam_u8 *p;
    size_t n;
} bytes_t;

static bytes_t iso, program;
static kam_u8 *seen; /* 1 = this sector was read */
static kam_win_t win;
static kam_blk_t blk;
static kam_fs_t fs;
static void *blocks[BLOCKS_MAX];
static int block_count;

static void die(const char *what) {
    printf("FAIL: %s\n", what);
    exit(2);
}

static bytes_t load(const char *path) {
    FILE *f = fopen(path, "rb");
    bytes_t b;
    long n = -1;
    if (!f || fseek(f, 0, SEEK_END) || (n = ftell(f)) < 0 ||
        fseek(f, 0, SEEK_SET))
        die("a file does not open");
    b.n = (size_t)n;
    b.p = malloc(b.n);
    if (!b.p || fread(b.p, 1, b.n, f) != b.n || fclose(f))
        die("a file does not read");
    return b;
}

static void save(const char *path, const kam_u8 *p, size_t n) {
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(p, 1, n, f) != n || fclose(f))
        die("a file cannot be written");
}

static int disc_read(void *ctx, kam_u64 lba, kam_u32 count, kam_u8 *buf) {
    (void)ctx;
    if (lba > iso.n / 512 || count > iso.n / 512 - lba)
        die("read outside of the disc");
    memset(seen + lba, 1, count);
    memcpy(buf, iso.p + lba * 512, (size_t)count * 512);
    return 0;
}

static void *get(void *ctx, kam_usize n) {
    (void)ctx;
    if (block_count == BLOCKS_MAX)
        die("more pieces of memory than the loader has");
    blocks[block_count] = malloc((size_t)n);
    if (!blocks[block_count])
        die("out of memory");
    return blocks[block_count++];
}

static void put_back(void) {
    while (block_count > 0)
        free(blocks[--block_count]);
}

static void to_wide(kam_char16 *wide, const char *path) {
    if (!kam_utf16(wide, KAM_WIN_PATH, path))
        die("the path is too long");
}

static const char *prepare(const kam_char16 *path) {
    kam_blk_init(&blk, disc_read, 0, 0, iso.n / 512);
    if (kam_udf_mount(&fs, &blk) != KAM_FS_OK)
        return "no UDF";
    if (kam_win_look(&fs) != KAM_WIN_SETUP)
        return "no setup disc";
    win.alloc = get;
    win.program = program.p;
    win.program_bytes = program.n;
    win.path = path;
    win.iso_bytes = iso.n;
    win.count = 0;
    kam_win_no_prompt(&win, &fs);
    return kam_win_prepare(&win, &fs);
}

/* Read the file from the changed disc. */
static void save_wim(const char *out) {
    kam_char16 wide[KAM_WIN_PATH];
    kam_node_t n;
    kam_u8 *wim;
    kam_blk_init(&blk, disc_read, 0, 0, iso.n / 512);
    to_wide(wide, "/sources/boot.wim");
    if (kam_udf_mount(&fs, &blk) != KAM_FS_OK ||
        kam_fs_find(&fs, wide, &n) != KAM_FS_OK)
        die("the changed disc does not read");
    wim = malloc((size_t)n.size);
    if (!wim || kam_fs_read(&fs, &n, 0, wim, n.size) != KAM_FS_OK)
        die("the changed file does not read");
    save(out, wim, (size_t)n.size);
    free(wim);
}

/* Lay the pieces over the disc. */
static int run(const char *path, const char *out) {
    kam_char16 wide[KAM_WIN_PATH];
    char name[1024];
    const char *why;
    kam_u32 i;
    to_wide(wide, path);
    why = prepare(wide);
    if (why) {
        printf("%s\n", why);
        return 1;
    }
    for (i = 0; i < win.count; i++) {
        const kam_overlay_t *o = &win.piece[i];
        printf("piece %llu %llu\n", o->at, o->bytes);
        if (o->at > iso.n || o->bytes > iso.n - o->at)
            die("a piece outside of the disc");
        memcpy(iso.p + o->at, o->data, (size_t)o->bytes);
    }
    put_back();
    save_wim(out);
    if (snprintf(name, sizeof(name), "%s.iso", out) >= (int)sizeof(name))
        die("the name is too long");
    save(name, iso.p, iso.n);
    return 0;
}

static kam_u64 seed;

static kam_u64 random64(void) {
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return seed;
}

static int fuzz(long runs) {
    static const kam_char16 path[] = {'\\', 'a', 0};
    kam_u64 *list = malloc(iso.n / 512 * sizeof(*list)), count = 0, i;
    long r, good = 0;
    if (!list || prepare(path))
        die("the healthy disc fails");
    put_back();
    for (i = 0; i < iso.n / 512; i++) {
        if (seen[i])
            list[count++] = i;
    }
    for (r = 0; r < runs; r++) {
        kam_u64 at[8];
        kam_u8 old[8];
        int n = 1 + (int)(random64() % 8), k;
        for (k = 0; k < n; k++) {
            at[k] = list[random64() % count] * 512 + random64() % 512;
            old[k] = iso.p[at[k]];
            iso.p[at[k]] = random64() % 4 ? (kam_u8)random64() : 0xFF;
        }
        good += prepare(path) == 0;
        put_back();
        while (n-- > 0)
            iso.p[at[n]] = old[n];
    }
    printf("fuzz: %ld runs, %ld without an error\n", runs, good);
    free(list);
    return 0;
}

/* The table and the pieces of a packed resource. */
static int unpack(size_t at, size_t bytes, size_t size) {
    static kam_lzx_t z;
    size_t n = (size + KAM_LZX_CHUNK - 1) / KAM_LZX_CHUNK, i, from = 0;
    kam_u8 *out = malloc(size), sum[32];
    const kam_u8 *p = iso.p + at, *base = p + (n - 1) * 4;
    if (!out || at + bytes > iso.n)
        die("no such resource");
    for (i = 0; i < n; i++) {
        size_t to = i + 1 < n ? kam_le32(p + i * 4) : bytes - (n - 1) * 4;
        size_t want = i + 1 < n ? KAM_LZX_CHUNK : size - i * KAM_LZX_CHUNK;
        if (to - from == want)
            memcpy(out + i * KAM_LZX_CHUNK, base + from, want);
        else if (kam_lzx_unpack(&z, base + from, to - from,
                                out + i * KAM_LZX_CHUNK, want))
            die("a piece does not unpack");
        from = to;
    }
    kam_sha256_once(out, size, sum);
    for (i = 0; i < 32; i++)
        printf("%02x", sum[i]);
    printf("\n");
    free(out);
    return 0;
}

static int run_disc(int argc, char **argv) {
    int r;
    program = load(argv[2]);
    seed = argc == 6 ? strtoull(argv[4], 0, 0) | 1 : 1;
    r = argc == 6 ? fuzz(strtol(argv[5], 0, 0)) : run(argv[3], argv[4]);
    put_back();
    free(program.p);
    return r;
}

int main(int argc, char **argv) {
    int r;
    if (argc != 5 && argc != 6)
        die("wrong arguments");
    iso = load(argv[1]);
    seen = calloc(iso.n / 512 + 1, 1);
    if (!seen)
        die("out of memory");
    r = argc == 6 && strcmp(argv[2], "unpack") == 0
            ? unpack(strtoull(argv[3], 0, 0), strtoull(argv[4], 0, 0),
                     strtoull(argv[5], 0, 0))
            : run_disc(argc, argv);
    free(iso.p);
    free(seen);
    return r;
}
