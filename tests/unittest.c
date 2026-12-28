/* KAM host unit tests. Compiles the freestanding sources with the host
 * toolchain and checks pure logic: SHA-256 vectors, ELF prepare/commit,
 * config parsing, ISO probing. Firmware-bound code (menu, boot services)
 * is covered by the QEMU matrix instead. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kam/acpi.h"
#include "kam/elf.h"
#include "kam/config.h"
#include "kam/console.h"
#include "kam/devpath.h"
#include "kam/edit.h"
#include "kam/fs.h"
#include "kam/part.h"
#include "kam/bzimage.h"
#include "kam/iso.h"
#include "kam/memmap.h"
#include "kam/menu.h"
#include "kam/sha256.h"

static int fails;

#define CHECK(c)                                                           \
    do {                                                                   \
        if (!(c)) {                                                        \
            printf("FAIL %d: %s\n", __LINE__, #c);                         \
            fails++;                                                       \
        }                                                                  \
    } while (0)

/* Text printed by the module under test. */
static char out_text[4096];
static kam_usize out_len;

static void out_reset(void) {
    out_len = 0;
    out_text[0] = 0;
}

static void out_putc(char c) {
    if (out_len + 1 < sizeof(out_text))
        out_text[out_len++] = c;
    out_text[out_len] = 0;
}

static void out_puts(const char *s) {
    while (*s)
        out_putc(*s++);
}

static void out_putu(kam_u64 v) {
    char tmp[24];
    snprintf(tmp, sizeof(tmp), "%llu", v);
    out_puts(tmp);
}

static void test_sha(void) {
    static const kam_u8 v112[] =
        "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"
        "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    static const kam_u8 e112[32] = {
        0x59, 0xF1, 0x09, 0xD9, 0x53, 0x3B, 0x2B, 0x70, 0xE7, 0xC3,
        0xB8, 0x14, 0xA2, 0xBD, 0x21, 0x8F, 0x78, 0xEA, 0x5D, 0x37,
        0x14, 0x45, 0x5B, 0xC6, 0x79, 0x87, 0xCF, 0x0D, 0x66, 0x43,
        0x99, 0xCF};
    kam_u8 out[32];
    kam_sha256_once((const kam_u8 *)"", 0, out);
    CHECK(out[0] == 0xE3 && out[31] == 0x55);
    kam_sha256_once((const kam_u8 *)"abc", 3, out);
    CHECK(out[0] == 0xBA && out[31] == 0xAD);
    kam_sha256_once(v112, sizeof(v112) - 1, out);
    CHECK(memcmp(out, e112, 32) == 0);
    CHECK(kam_ct_eq(e112, e112, 32) == 1);
    CHECK(kam_ct_eq(e112, out, 0) == 1);
    out[0] ^= 1;
    CHECK(kam_ct_eq(e112, out, 32) == 0);
}

static void elf_img(kam_u8 *b, kam_usize n, int good) {
    kam_usize i;
    for (i = 0; i < n; i++)
        b[i] = 0;
    b[0] = 0x7F;
    b[1] = 'E';
    b[2] = 'L';
    b[3] = good ? 'F' : 'X';
    b[4] = 2;
    b[5] = 1;
    b[16] = 2; /* ET_EXEC */
#if defined(__aarch64__)
    b[18] = 183; /* EM_AARCH64 */
#else
    b[18] = 62; /* EM_X86_64 */
#endif
    b[24] = 0x08; /* entry 0x100008: inside the LOAD segment */
    b[26] = 0x10;
    b[32] = 0x40; /* phoff */
    b[54] = 56;   /* phentsize */
    b[56] = 1;    /* phnum */
    /* phdr at 64: LOAD, offset 128, vaddr+paddr 0x100000, file 16, mem 32 */
    b[64] = 1;
    b[72] = 128;
    b[80] = 0x00;
    b[81] = 0x00;
    b[82] = 0x10;
    b[88] = 0x00;
    b[89] = 0x00;
    b[90] = 0x10;
    b[96] = 16;
    b[104] = 32;
    b[128] = 'K';
}

static void test_elf_commit(const kam_u8 *img) {
    static kam_u8 mem[64];
    kam_seg_t seg;
    memset(mem, 0xCC, sizeof(mem));
    seg.paddr = (kam_u64)(kam_usize)(mem + 16);
    seg.filesz = 16;
    seg.memsz = 32;
    seg.offset = 128;
    kam_elf_commit(img, &seg, 1);
    CHECK(mem[16] == 'K');
    CHECK(mem[32] == 0 && mem[47] == 0);
    CHECK(mem[15] == 0xCC && mem[48] == 0xCC);
}

static void test_elf(void) {
    kam_u8 img[256];
    kam_seg_t segs[KAM_ELF_MAXSEG];
    kam_usize nseg = 0;
    kam_u64 e;

    elf_img(img, sizeof(img), 1);
    e = kam_elf_prepare(img, sizeof(img), segs, &nseg);
    CHECK(e == 0x100008u);
    CHECK(nseg == 1);
    CHECK(segs[0].paddr == 0x100000u);
    CHECK(segs[0].filesz == 16 && segs[0].memsz == 32);
    test_elf_commit(img);
    elf_img(img, sizeof(img), 0);
    nseg = 0;
    CHECK(kam_elf_prepare(img, sizeof(img), segs, &nseg) == 0);
    elf_img(img, sizeof(img), 1);
    img[96] = 200; /* filesz 200 > memsz 32 */
    nseg = 0;
    CHECK(kam_elf_prepare(img, sizeof(img), segs, &nseg) == 0);
    elf_img(img, sizeof(img), 1);
    CHECK(kam_elf_prepare(img, 64, segs, &nseg) == 0); /* truncated */
    elf_img(img, sizeof(img), 1);
    img[24] = 0x40; /* entry outside any segment */
    img[26] = 0x00;
    nseg = 0;
    CHECK(kam_elf_prepare(img, sizeof(img), segs, &nseg) == 0);
    elf_img(img, sizeof(img), 1);
    img[56] = 2; /* phnum: second LOAD overlaps the first */
    img[120] = 1; /* type LOAD */
    img[128] = 144; /* offset */
    img[144] = 0x08; /* paddr 0x100008, inside first seg */
    img[146] = 0x10;
    img[152] = 16; /* filesz */
    img[160] = 16; /* memsz */
    nseg = 0;
    CHECK(kam_elf_prepare(img, sizeof(img), segs, &nseg) == 0);
}

static void elf_set64(kam_u8 *b, kam_u64 v) {
    int i;
    for (i = 0; i < 8; i++)
        b[i] = (kam_u8)(v >> (8 * i));
}

static int elf_rejected(const kam_u8 *img, kam_usize size) {
    kam_seg_t segs[KAM_ELF_MAXSEG];
    kam_usize nseg = 77;
    /* A refusal must leave the caller's count alone. */
    return kam_elf_prepare(img, size, segs, &nseg) == 0 && nseg == 77;
}

/* A kernel file is untrusted: sums that wrap around 2^64 must not pass
 * the bounds checks, and code for another machine must not start. */
static void test_elf_hostile(void) {
    kam_u8 img[256];

    elf_img(img, sizeof(img), 1);
    elf_set64(img + 72, ~(kam_u64)0 - 7); /* offset + filesz wraps to 8 */
    CHECK(elf_rejected(img, sizeof(img)));
    elf_img(img, sizeof(img), 1);
    elf_set64(img + 32, ~(kam_u64)0 - 7); /* phoff + table wraps */
    CHECK(elf_rejected(img, sizeof(img)));
    elf_img(img, sizeof(img), 1);
    elf_set64(img + 24, ~(kam_u64)0 - 1023); /* entry */
    elf_set64(img + 88, ~(kam_u64)0 - 1023); /* paddr in the last page */
    CHECK(elf_rejected(img, sizeof(img)));
    elf_img(img, sizeof(img), 1);
    img[18] = 243; /* EM_RISCV */
    CHECK(elf_rejected(img, sizeof(img)));
}

/* Firmware splits RAM into many small ranges. Touching ranges of one kind
 * must merge, others must not, and a full map must refuse new ranges. */
static void test_memmap(void) {
    static kam_memmap_t map;
    kam_u64 i;

    memset(&map, 0, sizeof(map));
    CHECK(kam_memmap_add(&map, 0x1000, 0x1000, 1, 0));
    CHECK(kam_memmap_add(&map, 0x2000, 0x1000, 1, 0)); /* after */
    CHECK(kam_memmap_add(&map, 0x0000, 0x1000, 1, 0)); /* before */
    CHECK(map.count == 1);
    CHECK(map.entries[0].base == 0 && map.entries[0].len == 0x3000);
    CHECK(kam_memmap_add(&map, 0x3000, 0x1000, 2, 0)); /* other type */
    CHECK(kam_memmap_add(&map, 0x4000, 0x1000, 2, 1)); /* other flags */
    CHECK(kam_memmap_add(&map, 0x6000, 0x1000, 2, 1)); /* gap */
    CHECK(map.count == 4);

    CHECK(kam_memmap_holds(&map, 0x0800, 0x2800, 1));
    CHECK(!kam_memmap_holds(&map, 0x0800, 0x2801, 1)); /* one byte over */
    CHECK(!kam_memmap_holds(&map, 0x3000, 0x0800, 1)); /* not free */
    CHECK(!kam_memmap_holds(&map, 0x0800, ~(kam_u64)0, 1)); /* wraps */

    for (i = map.count; i < KAM_MEMMAP_MAX; i++)
        CHECK(kam_memmap_add(&map, 0x100000 + i * 0x2000, 0x1000, 1, 0));
    CHECK(!kam_memmap_add(&map, 0x900000, 0x1000, 1, 0));
    CHECK(map.count == KAM_MEMMAP_MAX);
}

static void test_config(void) {
    static const char *ini =
        "timeout 1\ndefault 2\n"
        "password_salt S\n"
        "password_hash 9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00av\n"
        "[kernel]\nlabel K\npath \\KAM\\KERNEL.ELF\n"
        "[chain]\nlabel H\npath KAM/HELLO.EFI\n"
        "[bogus]\nlabel X\npath \\Y\n"
        "[iso]\nlabel no path\n"
        "[iso]\npath \\KAM\\TEST.ISO\n"
        "[linux]\nlabel L\npath \\KAM\\VMLINUZ\ninitrd \\KAM\\I\ncmdline ab cd\n";
    static kam_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    kam_config_parse((const kam_u8 *)ini, strlen(ini), &cfg);
    CHECK(cfg.list.count == 4);
    CHECK(cfg.timeout == 1 && cfg.def == 1);
    CHECK(cfg.has_pw == 0 && cfg.pw_error == 1); /* 'v' is no hex digit */
    CHECK(cfg.list.entries[0].kind == KAM_ENTRY_ELF);
    CHECK(cfg.list.entries[1].kind == KAM_ENTRY_EFI);
    CHECK(cfg.list.entries[1].path[0] == (kam_char16)'\\');
    CHECK(cfg.list.entries[2].kind == KAM_ENTRY_ISO);
    CHECK(cfg.list.entries[3].kind == KAM_ENTRY_LINUX);
    CHECK(strcmp(cfg.list.entries[3].cmdline, "ab cd") == 0);
    {
        static const char *ini2 = "password_salt S\n"
                                  "password_hash "
                                  "9f86d081884c7d659a2feaa0c55ad015a3bf4f1b"
                                  "2b0b822cd15d6c15b0f00a08\n";
        memset(&cfg, 0, sizeof(cfg));
        kam_config_parse((const kam_u8 *)ini2, strlen(ini2), &cfg);
        CHECK(cfg.has_pw == 1);
        CHECK(strcmp(cfg.pw_salt, "S") == 0);
        CHECK(cfg.pw_hash[0] == 0x9F && cfg.pw_hash[31] == 0x08);
    }
    {
        memset(&cfg, 0xAA, sizeof(cfg));
        kam_config_parse((const kam_u8 *)"", 0, &cfg);
        CHECK(cfg.list.count == 0 && cfg.timeout == 5 && cfg.has_pw == 0);
    }
}

#define PW_SALT "password_salt COST164\n"
#define PW_HASH                                                            \
    "password_hash 9f86d081884c7d659a2feaa0c55ad015"                       \
    "a3bf4f1b2b0b822cd15d6c15b0f00a08\n"

static kam_config_t pw_cfg;

static const kam_config_t *pw_parse(const char *ini, kam_usize n) {
    kam_config_parse((const kam_u8 *)ini, n, &pw_cfg);
    return &pw_cfg;
}

static int pw_locked(const char *ini) {
    const kam_config_t *c = pw_parse(ini, strlen(ini));
    return c->has_pw && !c->pw_error && strcmp(c->pw_salt, "COST164") == 0;
}

static int pw_stops(const char *ini) {
    return pw_parse(ini, strlen(ini))->pw_error;
}

/* The owner asked for a lock: it holds wherever the lines stand, and a
 * setting that cannot work must stop the boot instead of opening it. */
static void test_config_password(void) {
    CHECK(pw_locked("timeout 5\n" PW_SALT PW_HASH "[kernel]\npath \\K\n"));
    CHECK(pw_locked("[linux]\npath \\K\n\n" PW_SALT PW_HASH)); /* README */
    CHECK(pw_locked("[bogus]\n" PW_SALT PW_HASH));
    CHECK(pw_locked("\xEF\xBB\xBF" PW_SALT PW_HASH)); /* UTF-8 BOM */
    CHECK(pw_locked("password_salt COST164\r" PW_HASH)); /* CR line end */
    CHECK(pw_locked("Password_Salt COST164\nPASSWORD_HASH "
                    "9F86D081884C7D659A2FEAA0C55AD015"
                    "A3BF4F1B2B0B822CD15D6C15B0F00A08"));

    CHECK(pw_stops(PW_SALT "password_hash 9f86d081\n")); /* short */
    CHECK(pw_stops(PW_SALT "password_hash\n"));
    CHECK(pw_stops(PW_SALT)); /* hash line lost */
    CHECK(pw_stops(PW_SALT PW_HASH "password_hash zz\n"));
    CHECK(pw_stops("password kamboot\n")); /* no such key */
    CHECK(pw_stops("password_hash=9f86d081\n"));
    CHECK(pw_stops("password_salt "
                   "0123456789012345678901234567890123456789"
                   "0123456789012345678901234567890123456789\n" PW_HASH));
    CHECK(pw_parse("p\0a\0s\0s\0", 8)->pw_error); /* UTF-16 */

    CHECK(!pw_stops("timeout 5\n[kernel]\npath \\K\n"));
    CHECK(pw_cfg.has_pw == 0);
}

/* A value that does not fit is dropped and counted, never cut short. */
static void test_config_limits(void) {
    static char ini[16384];
    static char big[4097]; /* 4096 characters: one more than fits */
    const kam_list_t *l = &pw_cfg.list;
    memset(big, 'a', sizeof(big) - 1);
    snprintf(ini, sizeof(ini),
             "timeout abc\n[bogus]\ntimeout 0\n"
             "[linux]\npath \\K\ncmdline %s\n"
             "[linux]\npath \\L\ncmdline %.4095s\n[iso]\npath %.259s\n",
             big, big, big);
    kam_config_parse((const kam_u8 *)ini, strlen(ini), &pw_cfg);
    CHECK(pw_cfg.timeout == 5); /* neither "abc" nor the [bogus] line */
    CHECK(l->count == 2);
    CHECK(l->entries[0].cmdline[0] == 0);
    CHECK(strlen(l->entries[1].cmdline) == 4095);
    CHECK(l->skipped == 3);
}

/* More entries and more text than the list holds: what is there stays
 * whole, the rest is counted. */
static void test_config_full(void) {
    static char ini[400000];
    static char big[4001];
    const kam_list_t *l = &pw_cfg.list;
    kam_usize n = 0, i;
    memset(big, 'a', sizeof(big) - 1);
    for (i = 0; i < 130; i++)
        n += (kam_usize)snprintf(ini + n, sizeof(ini) - n,
                                 "[kernel]\npath \\K%d\n", (int)i);
    kam_config_parse((const kam_u8 *)ini, n, &pw_cfg);
    CHECK(l->count == 128 && l->skipped == 2);
    CHECK(l->entries[127].path[2] == '1' && l->entries[127].path[4] == '7');

    for (i = 0, n = 0; i < 40; i++)
        n += (kam_usize)snprintf(ini + n, sizeof(ini) - n,
                                 "[linux]\npath \\K\ncmdline %s\n", big);
    kam_config_parse((const kam_u8 *)ini, n, &pw_cfg);
    CHECK(l->skipped > 0);
    CHECK(l->used <= KAM_LIST_POOL);
    for (i = 0; i < l->count; i++) {
        kam_usize len = strlen(l->entries[i].cmdline);
        CHECK(len == 0 || len == 4000);
    }
}

/* ---------------- menu ---------------- */

/* A screen of 80x25 that takes its keys from a list. */
typedef struct fake_screen {
    char rows[25][KAM_LINE_MAX + 1];
    int selected; /* row with the selection bar */
    const kam_u32 *keys;
    int seconds; /* ticks so far; every tick is a second */
    int cursor;  /* row * 80 + column, -1 = hidden */
} fake_screen_t;

static void fake_clear(void *ctx) {
    fake_screen_t *f = (fake_screen_t *)ctx;
    memset(f->rows, 0, sizeof(f->rows));
    f->selected = -1;
}

static void fake_print(void *ctx, kam_u32 row, const kam_char16 *line,
                       int selected) {
    fake_screen_t *f = (fake_screen_t *)ctx;
    kam_usize i;
    CHECK(row < 25);
    CHECK(kam_strlen16(line) <= KAM_LINE_MAX);
    for (i = 0; line[i]; i++)
        f->rows[row][i] = (char)(line[i] < 128 ? line[i] : '#');
    f->rows[row][i] = 0;
    if (selected)
        f->selected = (int)row;
    else if (f->selected == (int)row)
        f->selected = -1;
}

static kam_u32 fake_key(void *ctx) {
    fake_screen_t *f = (fake_screen_t *)ctx;
    return *f->keys ? *f->keys++ : 0;
}

static int fake_tick(void *ctx) {
    ((fake_screen_t *)ctx)->seconds++;
    return 1;
}

static fake_screen_t fake;

static void fake_cursor(void *ctx, kam_u32 row, kam_u32 col, int on) {
    CHECK(!on || (row < 25 && col < 79));
    ((fake_screen_t *)ctx)->cursor = on ? (int)(row * 80 + col) : -1;
}

static const kam_screen_t fake_scr = {&fake,      80,       25,
                                      fake_clear, fake_print, fake_key,
                                      fake_tick,  fake_cursor};
static int menu_edits;

/* Path of the entry that starts after these keys. */
static char menu_run(const char *ini, const kam_u32 *keys) {
    kam_usize sel;
    kam_config_parse((const kam_u8 *)ini, strlen(ini), &pw_cfg);
    fake.keys = keys;
    fake.seconds = 0;
    sel = kam_menu_run(&fake_scr, &pw_cfg.list, pw_cfg.timeout,
                       kam_menu_default(&pw_cfg.list, pw_cfg.def),
                       "", &menu_edits);
    CHECK(sel < pw_cfg.list.count);
    return (char)pw_cfg.list.entries[sel].path[1];
}

#define KEYS(...) ((const kam_u32[]){__VA_ARGS__, 0})

static const char MENU_INI[] = "timeout 3\n"
                               "[kernel]\npath \\A\n[kernel]\npath \\B\n"
                               "[menu]\nlabel Old\n"
                               "[kernel]\npath \\C\n[kernel]\npath \\D\n"
                               "[menu]\nlabel Empty\n"
                               "[main]\n[kernel]\npath \\E\n";

static void test_menu_keys(void) {
    CHECK(menu_run(MENU_INI, KEYS(0)) == 'A'); /* nobody is there */
    CHECK(fake.seconds == 3);
    CHECK(menu_run(MENU_INI, KEYS(KAM_KEY_ENTER)) == 'A');
    CHECK(menu_run(MENU_INI, KEYS(KAM_KEY_DOWN, KAM_KEY_ENTER)) == 'B');
    CHECK(menu_run(MENU_INI, KEYS(KAM_KEY_UP, KAM_KEY_ENTER)) == 'E');
    CHECK(menu_run(MENU_INI, KEYS(KAM_KEY_END, KAM_KEY_DOWN,
                                  KAM_KEY_ENTER)) == 'A');
    CHECK(menu_run(MENU_INI, KEYS('2')) == 'B'); /* keys of an entry */
    CHECK(menu_run(MENU_INI, KEYS('9', 'z', '4')) == 'E');
    /* Into the submenu, and back out of it. */
    CHECK(menu_run(MENU_INI, KEYS('3', KAM_KEY_DOWN, KAM_KEY_ENTER)) == 'D');
    CHECK(menu_run(MENU_INI, KEYS('3', '1')) == 'C');
    CHECK(menu_run(MENU_INI, KEYS('3', KAM_KEY_ESC, KAM_KEY_UP,
                                  KAM_KEY_ENTER)) == 'B');
    CHECK(menu_run(MENU_INI, KEYS(KAM_KEY_ESC, KAM_KEY_ENTER)) == 'A');
}

/* The default may be any item of the main menu, a submenu too. */
static void test_menu_default(void) {
    static const char ini[] = "timeout 2\ndefault 2\n[kernel]\npath \\A\n"
                              "[menu]\n[kernel]\npath \\B\n";
    CHECK(menu_run(ini, KEYS(0)) == 'B');
    CHECK(menu_run("default 9\n[kernel]\npath \\A\n", KEYS(0)) == 'A');
    kam_config_parse((const kam_u8 *)"[menu]\n", 7, &pw_cfg);
    CHECK(kam_menu_default(&pw_cfg.list, 0) == KAM_MENU_STAY);
}

/* "e" asks for the editor, on entries with a command line alone. */
static void test_menu_edit(void) {
    static const char ini[] = "[kernel]\npath \\A\n[linux]\npath \\B\n"
                              "[chain]\npath \\C\n";
    CHECK(menu_run(ini, KEYS('e', '2')) == 'B' && !menu_edits);
    CHECK(menu_run(ini, KEYS(KAM_KEY_DOWN, 'e')) == 'B' && menu_edits);
    CHECK(menu_run(ini, KEYS(KAM_KEY_UP, 'E')) == 'C' && menu_edits);
    CHECK(menu_run(ini, KEYS(0)) == 'A' && !menu_edits);
}

/* ---------------- line editor ---------------- */

static char line_buf[4096];

/* Edit text with these keys. The result is in line_buf. */
static int edit_run(const char *text, kam_usize cap, const kam_u32 *keys) {
    memset(line_buf, 'Z', sizeof(line_buf)); /* nothing behind cap changes */
    strcpy(line_buf, text);
    fake.keys = keys;
    return kam_edit_run(&fake_scr, "label", line_buf, cap);
}

static void test_edit_keys(void) {
    CHECK(edit_run("ro quiet", 64, KEYS(' ', 'x', '~', KAM_KEY_ENTER)) == 1);
    CHECK(strcmp(line_buf, "ro quiet x~") == 0);
    CHECK(fake.cursor == -1);
    CHECK(edit_run("abc", 64, KEYS(KAM_KEY_LEFT, 'X', KAM_KEY_HOME, 'Y',
                                   KAM_KEY_RIGHT, KAM_KEY_DELETE,
                                   KAM_KEY_END, 0x7F, KAM_KEY_ENTER)) == 1);
    CHECK(strcmp(line_buf, "YaX") == 0);
    CHECK(edit_run("ab", 64, KEYS(KAM_KEY_BACKSPACE, KAM_KEY_ESC)) == 0);
    /* Nothing to remove at the ends, no control characters. */
    CHECK(edit_run("ab", 64, KEYS(KAM_KEY_DELETE, KAM_KEY_RIGHT, KAM_KEY_HOME,
                                  KAM_KEY_LEFT, KAM_KEY_BACKSPACE, 1, 9, 0xE7,
                                  KAM_KEY_PGUP, KAM_KEY_ENTER)) == 1);
    CHECK(strcmp(line_buf, "ab") == 0);
    CHECK(edit_run("", 64, KEYS(KAM_KEY_UP, KAM_KEY_DOWN, KAM_KEY_ENTER)));
    CHECK(line_buf[0] == 0);
}

/* A character of several bytes is one step and goes away as a whole. */
static void test_edit_utf8(void) {
    CHECK(edit_run("a\xC3\xBC\xE2\x82\xAC" "b", 64,
                   KEYS(KAM_KEY_LEFT, KAM_KEY_BACKSPACE, KAM_KEY_LEFT,
                        KAM_KEY_LEFT, KAM_KEY_DELETE, KAM_KEY_ENTER)) == 1);
    CHECK(strcmp(line_buf, "\xC3\xBC" "b") == 0);
    CHECK(edit_run("a\x1b[2J\xFF", 64, KEYS(KAM_KEY_ENTER)) == 1);
    CHECK(strcmp(fake.rows[3], "a?[2J?") == 0);
}

static void test_edit_full(void) {
    CHECK(edit_run("abcdefg", 8, KEYS('x', KAM_KEY_HOME, 'y',
                                      KAM_KEY_ENTER)) == 1);
    CHECK(strcmp(line_buf, "abcdefg") == 0 && line_buf[8] == 'Z');
    CHECK(edit_run("abcdefg", 8, KEYS(KAM_KEY_BACKSPACE, 'x', 'y',
                                      KAM_KEY_ENTER)) == 1);
    CHECK(strcmp(line_buf, "abcdefx") == 0 && line_buf[8] == 'Z');
}

/* Rows of 79 characters, 19 of them on the screen. */
static void test_edit_scroll(void) {
    static char text[4096];
    static kam_u32 keys[64];
    int i;
    for (i = 0; i < 4095; i++)
        text[i] = (char)('a' + i / 79 % 26);
    CHECK(edit_run(text, 4096, KEYS(KAM_KEY_ENTER)) == 1);
    CHECK(strcmp(line_buf, text) == 0);
    CHECK(fake.rows[21][0] == 'a' + 51 % 26 && fake.rows[3][0] == 'h');
    CHECK(edit_run(text, 4096, KEYS(KAM_KEY_HOME, KAM_KEY_ENTER)) == 1);
    CHECK(fake.rows[3][0] == 'a' && fake.rows[21][0] == 's');
    for (i = 0; i < 51; i++)
        keys[i] = KAM_KEY_UP;
    keys[i++] = KAM_KEY_DELETE; /* in row 0, where the end stands: column 66 */
    keys[i++] = KAM_KEY_ENTER;
    keys[i] = 0;
    CHECK(edit_run(text, 4096, keys) == 1);
    CHECK(strlen(line_buf) == 4094 && line_buf[77] == 'a' &&
          line_buf[78] == 'b');
    CHECK(fake.rows[3][78] == 'b' && fake.rows[4][78] == 'c');
    /* The row that the text leaves becomes empty. */
    text[80] = 0;
    CHECK(edit_run(text, 4096, KEYS(KAM_KEY_BACKSPACE, KAM_KEY_BACKSPACE,
                                    KAM_KEY_ENTER)) == 1);
    CHECK(strlen(line_buf) == 78 && fake.rows[4][0] == 0);
}

/* 60 entries on a screen with room for 19 of them. */
static void test_menu_scroll(void) {
    static char ini[4096];
    kam_menu_t m;
    kam_usize n = 0, i;
    for (i = 0; i < 60; i++)
        n += (kam_usize)snprintf(ini + n, sizeof(ini) - n,
                                 "[kernel]\nlabel L%d\npath \\%c\n", (int)i,
                                 (char)('0' + i));
    CHECK(menu_run(ini, KEYS(KAM_KEY_END, KAM_KEY_ENTER)) == '0' + 59);
    CHECK(strstr(fake.rows[fake.selected], "L59 [elf]") != 0);
    CHECK(menu_run(ini, KEYS(KAM_KEY_PGDN, KAM_KEY_PGDN, KAM_KEY_PGUP,
                             KAM_KEY_ENTER)) == '0' + 19);
    kam_menu_init(&m, &pw_cfg.list, 19);
    for (i = 0; i < 200; i++) { /* the bar never leaves the window */
        CHECK(m.sel == i % 60);
        CHECK(m.sel >= m.top && m.sel < m.top + m.height);
        CHECK(kam_menu_input(&m, KAM_KEY_DOWN) == KAM_MENU_STAY);
    }
}

/* Labels come from a file: no control character reaches the screen, and
 * none of them writes past the line. */
static void test_menu_text(void) {
    static char ini[1024];
    kam_char16 line[KAM_LINE_MAX + 1];
    kam_menu_t m;
    kam_usize i;
    CHECK(menu_run("[kernel]\npath \\A\nlabel a\x1b[2Jb\xC3\xBC\xF0\x9F"
                   "\x98\x80\xE2\x82\n",
                   KEYS(KAM_KEY_ENTER)) == 'A');
    CHECK(strcmp(fake.rows[2], "1) a?[2Jb#?? [elf]") == 0);
    memset(ini, 'w', sizeof(ini) - 1);
    memcpy(ini, "[kernel]\npath \\A\nlabel ", 23);
    ini[23 + 127] = '\n';
    kam_config_parse((const kam_u8 *)ini, 23 + 127, &pw_cfg);
    kam_menu_init(&m, &pw_cfg.list, 19);
    kam_menu_text(&m, 0, line);
    for (i = 0; line[i]; i++) {
    }
    CHECK(i == 3 + 127 + 6);
}

/* Offsets and the version rule from Documentation/arch/x86/boot.rst. */
static void test_bzimage(void) {
    kam_u8 head[KAM_BZ_HEAD];
    memset(head, 0, sizeof(head));
    head[0x239] = 0x10; /* no magic: the field means nothing */
    CHECK(kam_bz_cmdline_max(head) == 2047);
    memcpy(head + 0x202, "HdrS", 4);
    head[0x206] = 0x05;
    head[0x207] = 0x02; /* 2.05 has no cmdline_size */
    CHECK(kam_bz_cmdline_max(head) == 2047);
    head[0x206] = 0x0F;
    CHECK(kam_bz_cmdline_max(head) == 0x1000);
}

/* A header like the one of a distribution kernel: version 2.15, one setup
 * sector, 16MB wanted, 2MB alignment, 32MB needed. */
static void bz_head(kam_u8 *head) {
    memset(head, 0, KAM_BZ_HEAD);
    head[0x1F1] = 1;
    memcpy(head + 0x202, "HdrS\x0F\x02", 6);
    head[0x211] = 1;
    memcpy(head + 0x22C, "\xFF\xFF\xFF\x7F", 4);
    head[0x232] = 0x20;
    head[0x234] = 1;
    head[0x236] = 3;
    head[0x25B] = 1;
    head[0x263] = 2;
}

static int bz_refused(const kam_u8 *head, kam_u64 size) {
    kam_bz_t k;
    return kam_bz_parse(head, size, &k) != 0;
}

static void test_bz_parse(void) {
    kam_u8 head[KAM_BZ_HEAD];
    kam_bz_t k;
    bz_head(head);
    CHECK(kam_bz_parse(head, 5000000, &k) == 0);
    CHECK(k.setup == 1024 && k.payload == 5000000 - 1024);
    CHECK(k.prefer == 0x1000000 && k.window == 0x2000000);
    CHECK(k.align == 0x200000 && k.high);
    head[0x1F1] = 0; /* 0 means 4 */
    CHECK(kam_bz_parse(head, 5000000, &k) == 0 && k.setup == 5 * 512);
    bz_head(head);
    CHECK(bz_refused(head, 1024 + 0x200)); /* no byte at the entry */
    CHECK(bz_refused(head, 1024 + 0x2000001)); /* more than init_size */
    head[0x230] = 1; /* alignment: no power of two */
    CHECK(bz_refused(head, 5000000));
    bz_head(head);
    head[0x236] = 2; /* no 64-bit entry */
    CHECK(bz_refused(head, 5000000));
    bz_head(head);
    head[0x206] = 0x0B; /* 2.11 has no xloadflags */
    CHECK(bz_refused(head, 5000000));
    bz_head(head);
    head[0x202] = 'X';
    CHECK(bz_refused(head, 5000000));
}

static void test_bz_place(void) {
    static kam_memmap_t map;
    kam_u8 head[KAM_BZ_HEAD];
    kam_bz_t k;
    memset(&map, 0, sizeof(map));
    bz_head(head);
    CHECK(kam_bz_parse(head, 5000000, &k) == 0);
    kam_memmap_add(&map, 0x100000, 0x7F00000, KAM_MEM_FREE, 0); /* 128MB */
    CHECK(kam_bz_place(&map, &k, 0x8000000) == 0x1000000);
    CHECK(kam_bz_place(&map, &k, 0x2FFFFFF) == 0); /* one byte short */
    /* A hole at the wanted address: the next multiple of 2MB after it. */
    map.count = 0;
    kam_memmap_add(&map, 0x100000, 0x1000000, KAM_MEM_FREE, 0);
    kam_memmap_add(&map, 0x1300000, 0x6D00000, KAM_MEM_FREE, 0);
    CHECK(kam_bz_place(&map, &k, 0x8000000) == 0x1400000);
    k.align = 0; /* a kernel that cannot move */
    CHECK(kam_bz_place(&map, &k, 0x8000000) == 0);
    /* Free RAM above 4GB only counts when the kernel says so. */
    map.count = 0;
    kam_memmap_add(&map, 0x100000000ull, 0x40000000, KAM_MEM_FREE, 0);
    k.align = 0x200000;
    CHECK(kam_bz_place(&map, &k, 0x140000000ull) == 0x100000000ull);
    k.high = 0;
    CHECK(kam_bz_place(&map, &k, 0x140000000ull) == 0);
}

typedef struct iso_mem {
    const kam_u8 *img;
    kam_usize size;
} iso_mem_t;

static int iso_mem_read(void *ctx, kam_u32 lba, kam_u8 *out) {
    const iso_mem_t *m = (const iso_mem_t *)ctx;
    if (((kam_u64)lba + 1) * KAM_ISO_SECTOR > m->size)
        return 1;
    memcpy(out, m->img + (kam_usize)lba * KAM_ISO_SECTOR, KAM_ISO_SECTOR);
    return 0;
}

static int iso_report(const kam_u8 *img, kam_usize size) {
    iso_mem_t mem;
    kam_iso_io_t io;
    mem.img = img;
    mem.size = size;
    io.read = iso_mem_read;
    io.ctx = &mem;
    io.puts = out_puts;
    io.putc = out_putc;
    io.putu = out_putu;
    out_reset();
    return kam_iso_boot_report(&io);
}

/* Directory record written from the field table in ECMA-119 9.1. */
static kam_usize iso_record(kam_u8 *r, kam_u8 flags, const char *name,
                            kam_u8 nlen) {
    kam_u8 len = (kam_u8)(33 + nlen + (nlen % 2 == 0));
    memset(r, 0, len);
    r[0] = len;
    r[2] = 18;     /* extent */
    r[11] = 0x08;  /* data length 2048 */
    r[25] = flags;
    r[28] = 1;     /* volume sequence number, little-endian half */
    r[31] = 1;     /* big-endian half */
    r[32] = nlen;
    memcpy(r + 33, name, nlen);
    return len;
}

#define ISO_SECTORS 21u
#define ISO_SEC(img, n) ((img) + (n) * KAM_ISO_SECTOR)

/* A volume written from ECMA-119 (PVD, records) and El Torito. */
static void iso_img(kam_u8 *img, kam_u8 platform) {
    kam_u8 *pvd = ISO_SEC(img, 16), *br = ISO_SEC(img, 17);
    kam_u8 *dir = ISO_SEC(img, 18), *cat = ISO_SEC(img, 19);
    kam_u32 sum = 0, i;
    memset(img, 0, ISO_SECTORS * KAM_ISO_SECTOR);
    memcpy(pvd, "\x01" "CD001\x01", 7);
    pvd[129] = 0x08; /* block size 2048, both byte orders */
    pvd[130] = 0x08;
    iso_record(pvd + 156, 2, "\0", 1);
    memcpy(br + 1, "CD001\x01" "EL TORITO SPECIFICATION", 29);
    br[71] = 19;
    dir += iso_record(dir, 2, "\0", 1);
    dir += iso_record(dir, 2, "\1", 1);
    dir += iso_record(dir, 2, "BOOT", 4);
    iso_record(dir, 0, "README.MD;1", 11);
    cat[0] = 1;
    cat[1] = platform;
    cat[30] = 0x55;
    cat[31] = 0xAA;
    for (i = 0; i < 32; i += 2)
        sum += (kam_u32)cat[i] | ((kam_u32)cat[i + 1] << 8);
    cat[28] = (kam_u8)(0u - sum);
    cat[29] = (kam_u8)((0u - sum) >> 8);
    cat[32] = 0x88;
    cat[38] = 4;  /* sector count */
    cat[40] = 20; /* boot image LBA */
}

static void test_iso(void) {
    static kam_u8 img[ISO_SECTORS * KAM_ISO_SECTOR];
    kam_u8 *file = ISO_SEC(img, 18) + 34 + 34 + 38;

    iso_img(img, 0);
    CHECK(iso_report(img, sizeof(img)) == 0);
    CHECK(strstr(out_text, "ISO file: README.MD\n") != NULL);
    CHECK(strstr(out_text, "ISO file: BOOT") == NULL); /* a directory */
    CHECK(strstr(out_text, "sectors 4 at 20\n") != NULL);
    iso_img(img, 0xEF); /* UEFI-only media */
    CHECK(iso_report(img, sizeof(img)) == 0);

    CHECK(iso_report(img, sizeof(img) - 1) != 0); /* boot image cut off */
    file[32] = 200; /* name longer than its record */
    CHECK(iso_report(img, sizeof(img)) != 0);
    iso_img(img, 0);
    file[0] = 20; /* record shorter than its fixed part */
    CHECK(iso_report(img, sizeof(img)) != 0);
    iso_img(img, 0);
    ISO_SEC(img, 16)[1] = 'X';
    CHECK(iso_report(img, sizeof(img)) != 0);
    iso_img(img, 0);
    ISO_SEC(img, 19)[28] ^= 1; /* catalog checksum */
    CHECK(iso_report(img, sizeof(img)) != 0);
    iso_img(img, 0);
    ISO_SEC(img, 17)[74] = 0xFF; /* catalog far outside the image */
    CHECK(iso_report(img, sizeof(img)) != 0);
}

static kam_status_t con_capture(struct kam_simple_text_out *self,
                                const kam_char16 *s) {
    (void)self;
    while (*s)
        out_putc((char)*s++);
    return KAM_EFI_SUCCESS;
}

/* The UEFI console needs CR+LF, and no string length may overrun the
 * conversion buffer (AddressSanitizer reports an overrun). */
static void test_console(void) {
    static kam_system_table_t st;
    static kam_simple_text_out_t out;
    char in[301];
    char want[302];
    kam_usize n;

    out.output_string = con_capture;
    st.con_out = &out;
    for (n = 0; n + 1 < sizeof(in); n++) {
        memset(in, 'x', n);
        in[n] = '\n';
        in[n + 1] = 0;
        memset(want, 'x', n);
        memcpy(want + n, "\r\n", 3);
        out_reset();
        kam_puts(&st, in);
        CHECK(strcmp(out_text, want) == 0);
    }
    out_reset();
    kam_puts(&st, "\na\n\nb");
    CHECK(strcmp(out_text, "\r\na\r\n\r\nb") == 0);
}

static kam_u8 acpi_rsdp[36], acpi_xsdt[52], acpi_spcr[80];

/* Tables written from the ACPI specification (RSDP, XSDT) and the SPCR
 * specification, with a PL011 at 0x87E024000000. */
static void acpi_tables(void) {
    memset(acpi_rsdp, 0, sizeof(acpi_rsdp));
    memset(acpi_xsdt, 0, sizeof(acpi_xsdt));
    memset(acpi_spcr, 0, sizeof(acpi_spcr));
    memcpy(acpi_rsdp, "RSD PTR ", 8);
    acpi_rsdp[15] = 2;
    elf_set64(acpi_rsdp + 24, (kam_u64)(kam_usize)acpi_xsdt);
    memcpy(acpi_xsdt, "XSDT", 4);
    acpi_xsdt[4] = sizeof(acpi_xsdt);
    elf_set64(acpi_xsdt + 36, (kam_u64)(kam_usize)acpi_xsdt);
    elf_set64(acpi_xsdt + 44, (kam_u64)(kam_usize)acpi_spcr);
    memcpy(acpi_spcr, "SPCR", 4);
    acpi_spcr[4] = sizeof(acpi_spcr);
    acpi_spcr[36] = 3; /* ARM PL011 */
    elf_set64(acpi_spcr + 44, 0x87E024000000u);
}

/* A wrong address hangs the machine, so everything that is not surely a
 * PL011 in system memory must give 0. */
static void test_acpi(void) {
    acpi_tables();
    CHECK(kam_acpi_pl011(acpi_rsdp) == 0x87E024000000u);
    acpi_spcr[36] = 0x0E; /* SBSA generic UART */
    CHECK(kam_acpi_pl011(acpi_rsdp) == 0x87E024000000u);
    acpi_spcr[36] = 0; /* 16550 */
    CHECK(kam_acpi_pl011(acpi_rsdp) == 0);
    acpi_tables();
    acpi_spcr[40] = 1; /* I/O port space */
    CHECK(kam_acpi_pl011(acpi_rsdp) == 0);
    acpi_tables();
    acpi_spcr[4] = 44; /* ends before the address */
    CHECK(kam_acpi_pl011(acpi_rsdp) == 0);
    acpi_tables();
    acpi_xsdt[4] = 44; /* no room for the second entry */
    CHECK(kam_acpi_pl011(acpi_rsdp) == 0);
    acpi_tables();
    acpi_xsdt[7] = 0xFF; /* absurd length */
    CHECK(kam_acpi_pl011(acpi_rsdp) == 0);
    acpi_tables();
    elf_set64(acpi_rsdp + 24, 0);
    CHECK(kam_acpi_pl011(acpi_rsdp) == 0);
    acpi_tables();
    acpi_rsdp[15] = 0; /* ACPI 1.0 has no XSDT */
    CHECK(kam_acpi_pl011(acpi_rsdp) == 0);
}

/* The loader finds its own file by the device path the firmware gives. */
static void test_devpath_names(void) {
    static const kam_u16 self[] = {'\\', 'g', '.', 'e', 'f', 'i', 0};
    static const kam_u16 more[] = {'\\', 'G', '.', 'E', 'F', 'I', 'X', 0};
    static const kam_u16 less[] = {'\\', 'G', '.', 'E', 'F', 0};
    /* A partition node, the file node, the end node. */
    kam_u8 path[] = {4, 1, 8, 0, 1, 2, 3, 4,
                     4, 4, 18, 0, '\\', 0, 'G', 0, '.', 0, 'E', 0,
                     'F', 0, 'I', 0, 0, 0,
                     0x7F, 0xFF, 4, 0};
    CHECK(kam_devpath_names(path, self));
    CHECK(!kam_devpath_names(path, more));
    CHECK(!kam_devpath_names(path, less));
    path[8] = 3; /* no file node at all */
    CHECK(!kam_devpath_names(path, self));
    path[8] = 4;
    path[10] = 0; /* a node without a length */
    CHECK(!kam_devpath_names(path, self));
}

/* text as a file node and an end node. */
static void file_devpath(kam_u8 *path, const char *text) {
    kam_usize n = strlen(text) + 1, i;
    path[0] = path[1] = 4;
    path[2] = (kam_u8)(4 + n * 2);
    path[3] = 0;
    for (i = 0; i < n; i++) {
        path[4 + i * 2] = (kam_u8)text[i];
        path[5 + i * 2] = 0;
    }
    memcpy(path + 4 + n * 2, "\x7F\xFF\x04\x00", 4);
}

static int beside(const char *own, const char *file) {
    static kam_u8 path[256];
    kam_u16 wide[64];
    kam_usize i;
    file_devpath(path, own);
    for (i = 0; i <= strlen(file); i++)
        wide[i] = (kam_u8)file[i];
    return kam_devpath_beside(path, wide);
}

static void test_devpath_beside(void) {
    CHECK(beside("\\EFI\\KAM\\grubx64.efi", "\\efi\\kam\\shimx64.efi"));
    CHECK(!beside("\\EFI\\KAM\\grubx64.efi", "\\EFI\\debian\\shimx64.efi"));
    CHECK(!beside("\\EFI\\KAM\\grubx64.efi", "\\EFI\\KAMX\\shimx64.efi"));
    CHECK(!beside("\\EFI\\KAM\\grubx64.efi", "\\EFI\\shimx64.efi"));
    CHECK(!beside("\\EFI\\grubx64.efi", "\\EFI\\KAM\\shimx64.efi"));
    CHECK(beside("\\a.efi", "\\b.efi"));
    CHECK(!beside("", "\\b.efi"));
}

/* A sparse disk: sectors nobody wrote read as zero. */
#define DISK_SLOTS 24
#define VOL 2048u /* partition start */

typedef struct disk {
    kam_u64 lba[DISK_SLOTS];
    kam_u8 data[DISK_SLOTS][512];
    int used;
    kam_u64 bad_lba; /* this sector gives a read error, 0 = none */
} disk_t;

static disk_t disk;
static kam_fs_t fat;
static kam_blk_t fat_blk;

static kam_u8 *sec(kam_u64 lba) {
    int i;
    for (i = 0; i < disk.used; i++) {
        if (disk.lba[i] == lba)
            return disk.data[i];
    }
    CHECK(disk.used < DISK_SLOTS);
    disk.lba[disk.used] = lba;
    return disk.data[disk.used++];
}

static int disk_read(void *ctx, kam_u64 lba, kam_u32 count, kam_u8 *buf) {
    int i;
    (void)ctx;
    memset(buf, 0, (size_t)count * 512);
    for (i = 0; i < disk.used; i++) {
        if (disk.lba[i] >= lba && disk.lba[i] < lba + count)
            memcpy(buf + (disk.lba[i] - lba) * 512, disk.data[i], 512);
    }
    return disk.bad_lba != 0 && disk.bad_lba >= lba &&
           disk.bad_lba < lba + count;
}

static void put16(kam_u8 *p, kam_u32 v) {
    p[0] = (kam_u8)v;
    p[1] = (kam_u8)(v >> 8);
}

static void put32(kam_u8 *p, kam_u32 v) {
    put16(p, v);
    put16(p + 2, v >> 16);
}

/* Boot sectors from the FAT specification, one sector per cluster.
 * FAT16: FATs at 1 and 18, root at 35, data at 36, 4200 clusters.
 * FAT32: FAT at 32, data at 545, 65600 clusters, root in cluster 2. */
static kam_u8 *boot_sector(int fat32) {
    kam_u8 *b;
    memset(&disk, 0, sizeof(disk));
    b = sec(VOL);
    put16(b + 11, 512);
    b[13] = 1;
    put16(b + 14, fat32 ? 32 : 1);
    b[16] = fat32 ? 1 : 2;
    put16(b + 17, fat32 ? 0 : 16);
    put16(b + 19, fat32 ? 0 : 36 + 4200);
    put16(b + 22, fat32 ? 0 : 17);
    put32(b + 32, fat32 ? 32 + 513 + 65600 : 0);
    put32(b + 36, fat32 ? 513 : 0);
    put32(b + 44, fat32 ? 2 : 0);
    b[510] = 0x55;
    b[511] = 0xAA;
    return b;
}

static kam_u8 *cluster(int fat32, kam_u32 c) {
    return sec(VOL + (fat32 ? 545 : 36) + c - 2);
}

static void link_to(int fat32, kam_u32 c, kam_u32 next) {
    if (fat32)
        put32(sec(VOL + 32 + c / 128) + c % 128 * 4, next | 0xA0000000u);
    else
        put16(sec(VOL + 1 + c / 256) + c % 256 * 2, next);
}

static void short_rec(kam_u8 *r, const char *name11, kam_u8 attr, kam_u32 c,
                      kam_u32 size) {
    memcpy(r, name11, 11);
    r[11] = attr;
    put16(r + 20, c >> 16);
    put16(r + 26, c);
    put32(r + 28, size);
}

/* One long-name record: number n (with 0x40 on the last), 13 characters. */
static void long_rec(kam_u8 *r, kam_u8 n, const char *part, kam_u8 sum) {
    static const int at[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
    size_t i, len = strlen(part);
    memset(r, 0, 32);
    r[0] = n;
    r[11] = 0x0F;
    r[13] = sum;
    for (i = 0; i < 13; i++) /* a zero ends the name, 0xFFFF fills up */
        put16(r + at[i], i > len ? 0xFFFFu : (kam_u8)part[i]);
}

/* \KAM\KERNEL-6.18-LTS.ELF (short name KERNEL~1.ELF), 1000 bytes in the
 * clusters 5 and 9. The root holds a volume label named KAM first. */
static void fat_volume(int fat32) {
    kam_u32 end = fat32 ? 0x0FFFFFFFu : 0xFFFFu;
    kam_u8 *root, *dir;
    boot_sector(fat32);
    root = fat32 ? cluster(1, 2) : sec(VOL + 35);
    short_rec(root, "KAM        ", 0x08, 0, 0);
    short_rec(root + 32, "KAM        ", 0x10, 3, 0);
    if (fat32)
        link_to(1, 2, end);
    link_to(fat32, 3, end);
    dir = cluster(fat32, 3);
    /* 0x9D: checksum of "KERNEL~1ELF" by the formula of the spec. */
    long_rec(dir, 0x42, "TS.ELF", 0x9D);
    long_rec(dir + 32, 0x01, "kernel-6.18-L", 0x9D);
    short_rec(dir + 64, "KERNEL~1ELF", 0x20, 5, 1000);
    link_to(fat32, 5, 9);
    link_to(fat32, 9, end);
    memset(cluster(fat32, 5), 'a', 512);
    memset(cluster(fat32, 9), 'b', 512);
}

static kam_fs_status_t fat_find(const char *path, kam_node_t *f) {
    kam_char16 wide[64];
    kam_usize i;
    for (i = 0; path[i]; i++)
        wide[i] = (kam_char16)path[i];
    wide[i] = 0;
    return kam_fs_find(&fat, wide, f);
}

static kam_fs_status_t fat_mount(void) {
    kam_blk_init(&fat_blk, disk_read, 0, VOL, 70000);
    return kam_fs_mount(&fat, &fat_blk);
}

static void test_fat_files(int fat32) {
    kam_node_t f;
    kam_u8 *buf = malloc(1024); /* AddressSanitizer guards its end */
    CHECK(buf != NULL);
    fat_volume(fat32);
    CHECK(fat_mount() == KAM_FS_OK);
    CHECK(fat_find("\\kam\\Kernel-6.18-lts.elf", &f) == KAM_FS_OK);
    CHECK(f.size == 1000);
    CHECK(kam_fs_read(&fat, &f, 0, buf, f.size) == KAM_FS_OK);
    CHECK(buf[0] == 'a' && buf[511] == 'a' && buf[512] == 'b' &&
          buf[999] == 'b');
    CHECK(fat_find("\\KAM\\KERNEL~1.ELF", &f) == KAM_FS_OK);
    CHECK(fat_find("\\KAM\\KERNEL-6.18", &f) == KAM_FS_MISSING);
    CHECK(fat_find("\\KAM\\KERNEL-6.18-LTS.ELF.OLD", &f) == KAM_FS_MISSING);
    CHECK(fat_find("\\KAM", &f) == KAM_FS_OK && f.type == KAM_NODE_DIR);
    short_rec(cluster(fat32, 5), "X          ", 0x20, 9, 1);
    CHECK(fat_find("\\KAM\\KERNEL~1.ELF\\X", &f) == KAM_FS_MISSING);

    cluster(fat32, 3)[13] ^= 1; /* long name of another file */
    cluster(fat32, 3)[32 + 13] ^= 1;
    CHECK(fat_mount() == KAM_FS_OK); /* the old sector is in the cache */
    CHECK(fat_find("\\KAM\\KERNEL-6.18-LTS.ELF", &f) == KAM_FS_MISSING);
    CHECK(fat_find("\\KAM\\KERNEL~1.ELF", &f) == KAM_FS_OK);

    link_to(fat32, 5, 0); /* the chain runs into a free cluster */
    CHECK(fat_mount() == KAM_FS_OK);
    CHECK(kam_fs_read(&fat, &f, 0, buf, f.size) == KAM_FS_BROKEN);
    link_to(fat32, 5, 0x0FFFFFF0u); /* and out of the volume */
    CHECK(fat_mount() == KAM_FS_OK);
    CHECK(kam_fs_read(&fat, &f, 0, buf, f.size) == KAM_FS_BROKEN);
    free(buf);
}

/* A directory chain that runs in a circle must end, and a read error must
 * not look like a missing file: KAM.INI may hold a password. */
static void test_fat_directories(int fat32) {
    kam_node_t f;
    kam_u32 i;
    fat_volume(fat32);
    for (i = 0; i < 16; i++)
        short_rec(cluster(fat32, 3) + i * 32, "OTHER   BIN", 0x20, 5, 1);
    link_to(fat32, 3, 3);
    CHECK(fat_mount() == KAM_FS_OK);
    CHECK(fat_find("\\KAM\\KAM.INI", &f) == KAM_FS_BROKEN);
    fat_volume(fat32);
    disk.bad_lba = VOL + (fat32 ? 545 : 36) + 1;
    CHECK(fat_mount() == KAM_FS_OK);
    CHECK(fat_find("\\KAM\\KAM.INI", &f) == KAM_FS_BROKEN);
}

/* Long-name records with the highest legal number and one above it. The
 * name buffer must hold the first and the second must not reach it. */
static void test_fat_long_name_limits(void) {
    kam_node_t f;
    kam_u8 *dir;
    fat_volume(0);
    dir = cluster(0, 3);
    long_rec(dir, 0x54, "abcdefghijklm", 0x9D);
    long_rec(dir + 32, 0x5F, "abcdefghijklm", 0x9D);
    CHECK(fat_mount() == KAM_FS_OK);
    CHECK(fat_find("\\KAM\\KERNEL~1.ELF", &f) == KAM_FS_OK);
    CHECK(fat_find("\\KAM\\abcdefghijklm", &f) == KAM_FS_MISSING);
}

static void test_fat_boot_sector(void) {
    boot_sector(0)[13] = 3; /* no power of two */
    put16(sec(VOL) + 19, 36 + 3 * 4200);
    CHECK(fat_mount() == KAM_FS_MISSING);
    boot_sector(0)[13] = 0;
    CHECK(fat_mount() == KAM_FS_MISSING);
    boot_sector(0)[16] = 0; /* no FAT */
    CHECK(fat_mount() == KAM_FS_MISSING);
    boot_sector(0)[12] = 4; /* 1024-byte sectors */
    CHECK(fat_mount() == KAM_FS_MISSING);
    boot_sector(0)[511] = 0;
    CHECK(fat_mount() == KAM_FS_MISSING);
    put16(boot_sector(0) + 19, 36 + 4000); /* FAT12 */
    CHECK(fat_mount() == KAM_FS_UNSUPPORTED);
    put16(boot_sector(0) + 19, 30); /* ends before its data */
    CHECK(fat_mount() == KAM_FS_UNSUPPORTED);
    put16(boot_sector(0) + 22, 16); /* FAT too short for the clusters */
    put16(sec(VOL) + 19, 34 + 4200);
    CHECK(fat_mount() == KAM_FS_UNSUPPORTED);
    put32(boot_sector(1) + 44, 1); /* no such root cluster */
    CHECK(fat_mount() == KAM_FS_BROKEN);
    put32(boot_sector(1) + 36, 0xFFFFFFFFu); /* sums must not wrap */
    CHECK(fat_mount() == KAM_FS_UNSUPPORTED);
}

/* Listing and names: what the menu and "volume" in KAM.INI work with. */
static void test_fat_list(int fat32) {
    kam_dirent_t d;
    kam_node_t dir;
    kam_u64 pos = 0;
    kam_u8 *b;
    fat_volume(fat32);
    b = sec(VOL) + (fat32 ? 66 : 38);
    b[0] = 0x29;
    put32(b + 1, 0x5BCC12A9u);
    memcpy(b + 5, "MY DISK    ", 11);
    CHECK(fat_mount() == KAM_FS_OK);
    CHECK(kam_fs_is(&fat, "5BCC-12A9") && kam_fs_is(&fat, "5bcc-12a9"));
    CHECK(kam_fs_is(&fat, "MY DISK"));
    CHECK(!kam_fs_is(&fat, "MY DIS") && !kam_fs_is(&fat, ""));
    CHECK(kam_fs_next(&fat, &fat.root, &pos, &d) == KAM_FS_OK);
    CHECK(strcmp(d.name, "KAM") == 0 && d.node.type == KAM_NODE_DIR);
    dir = d.node;
    CHECK(kam_fs_next(&fat, &fat.root, &pos, &d) == KAM_FS_MISSING);
    pos = 0;
    CHECK(kam_fs_next(&fat, &dir, &pos, &d) == KAM_FS_OK);
    CHECK(strcmp(d.name, "kernel-6.18-LTS.ELF") == 0);
    CHECK(d.node.size == 1000);
    CHECK(kam_fs_next(&fat, &dir, &pos, &d) == KAM_FS_MISSING);
}

/* Reads that start inside of a cluster, and past the end of the file. */
static void test_fat_offsets(void) {
    kam_node_t f;
    kam_u8 b[4];
    fat_volume(0);
    CHECK(fat_mount() == KAM_FS_OK);
    CHECK(fat_find("\\KAM\\KERNEL~1.ELF", &f) == KAM_FS_OK);
    CHECK(kam_fs_read(&fat, &f, 510, b, 4) == KAM_FS_OK);
    CHECK(memcmp(b, "aabb", 4) == 0);
    CHECK(kam_fs_read(&fat, &f, 998, b, 2) == KAM_FS_OK && b[1] == 'b');
    CHECK(kam_fs_read(&fat, &f, 998, b, 3) == KAM_FS_BROKEN);
    CHECK(kam_fs_read(&fat, &f, ~(kam_u64)0, b, 2) == KAM_FS_BROKEN);
}

/* ---------------- partitions ---------------- */

static kam_blk_t part_blk;
static kam_parts_t parts;

static void mbr_entry(kam_u64 lba, int slot, kam_u8 type, kam_u32 start,
                      kam_u32 count) {
    kam_u8 *s = sec(lba);
    s[446 + slot * 16 + 4] = type;
    put32(s + 446 + slot * 16 + 8, start);
    put32(s + 446 + slot * 16 + 12, count);
    s[510] = 0x55;
    s[511] = 0xAA;
}

static int parts_open(void) {
    kam_blk_init(&part_blk, disk_read, 0, 0, 100000);
    return kam_parts_open(&parts, &part_blk);
}

static int part_is(kam_u64 start, kam_u64 count, kam_u8 type) {
    kam_part_t p;
    return kam_parts_next(&parts, &p) && p.start == start &&
           p.count == count && p.type == type;
}

static void test_mbr(void) {
    kam_part_t p;
    memset(&disk, 0, sizeof(disk));
    CHECK(!parts_open()); /* an empty disk */
    mbr_entry(0, 0, 0x83, 2048, 1000);
    mbr_entry(0, 1, 0x05, 10000, 50000);
    mbr_entry(0, 2, 0x0C, 99000, 1001); /* one sector too long */
    mbr_entry(0, 3, 0x0C, 99000, 1000);
    mbr_entry(10000, 0, 0x83, 63, 100); /* from its own table */
    mbr_entry(10000, 1, 0x05, 2000, 500); /* from the first table */
    mbr_entry(12000, 0, 0x82, 63, 200);
    mbr_entry(12000, 1, 0x05, 2000, 500); /* a circle */
    CHECK(parts_open());
    CHECK(part_is(2048, 1000, 0x83));
    CHECK(part_is(99000, 1000, 0x0C));
    CHECK(part_is(10063, 100, 0x83));
    CHECK(part_is(12063, 200, 0x82));
    while (kam_parts_next(&parts, &p)) { /* it ends */
    }
}

static void put64(kam_u8 *p, kam_u64 v) {
    put32(p, (kam_u32)v);
    put32(p + 4, (kam_u32)(v >> 32));
}

static void gpt_header(kam_u64 lba, kam_u32 table) {
    kam_u8 *h = sec(lba);
    memcpy(h, "EFI PART", 8);
    put64(h + 72, table);
    put32(h + 80, 128);
    put32(h + 84, 128);
}

static void gpt_entry(kam_u64 lba, int slot, kam_u64 first, kam_u64 last) {
    kam_u8 *e = sec(lba) + slot * 128;
    e[0] = 0xAF;
    put64(e + 32, first);
    put64(e + 40, last);
}

static void test_gpt(void) {
    kam_part_t p;
    memset(&disk, 0, sizeof(disk));
    mbr_entry(0, 0, 0xEE, 1, 0xFFFFFFFFu);
    CHECK(!parts_open()); /* no header at all */
    gpt_header(1, 2);
    gpt_entry(2, 0, 2048, 4095);
    gpt_entry(2, 1, 5000, 4000); /* ends before it starts */
    gpt_entry(2, 2, 5000, 100000); /* one sector behind the disk */
    gpt_entry(3, 0, 5000, ~(kam_u64)0);
    gpt_entry(3, 1, 6000, 99999);
    CHECK(parts_open());
    CHECK(part_is(2048, 2048, 0));
    CHECK(part_is(6000, 94000, 0));
    CHECK(!kam_parts_next(&parts, &p));
    sec(1)[0] = 'X'; /* the copy at the end takes over */
    gpt_header(99999, 2);
    CHECK(parts_open() && part_is(2048, 2048, 0));
}

static void test_utf(void) {
    static const kam_char16 wide[] = {'a', 0xFC, 0x20AC, 0xD83D, 0xDE00, 0};
    static const char text[] = "a\xC3\xBC\xE2\x82\xAC\xF0\x9F\x98\x80";
    kam_char16 w[8];
    char s[16];
    CHECK(kam_utf8(s, sizeof(s), wide) && strcmp(s, text) == 0);
    CHECK(kam_utf16(w, 8, text) && memcmp(w, wide, sizeof(wide)) == 0);
    CHECK(!kam_utf8(s, 10, wide)); /* 10 bytes and the terminator */
    CHECK(!kam_utf16(w, 5, text));
    CHECK(kam_utf16(w, 8, "\xE2\x82") && w[0] == 0xFFFD && w[1] == 0);
}

static void test_fat(void) {
    int fat32;
    for (fat32 = 0; fat32 < 2; fat32++) {
        test_fat_files(fat32);
        test_fat_directories(fat32);
        test_fat_list(fat32);
    }
    test_fat_long_name_limits();
    test_fat_boot_sector();
    test_fat_offsets();
}

static void test_memmap_top(void) {
    static kam_memmap_t map;
    memset(&map, 0, sizeof(map));
    CHECK(kam_memmap_add(&map, 0, 0x9F000, KAM_MEM_FREE, 0));
    CHECK(kam_memmap_add(&map, 0x100000, 0x700000, KAM_MEM_FREE, 0));
    CHECK(kam_memmap_add(&map, 0x800000, 0x800000, 2, 0));
    CHECK(kam_memmap_add(&map, 0x3FF00000, 0x200000, KAM_MEM_FREE, 0));
    CHECK(kam_memmap_top(&map, 0x1800, 0x100000, 0x40000000) == 0x3FFFE000);
    CHECK(kam_memmap_top(&map, 0x200000, 0x100000, 0x40000000) == 0x600000);
    CHECK(kam_memmap_top(&map, 0x700001, 0x100000, 0x40000000) == 0);
    CHECK(kam_memmap_top(&map, 0x1000, 0x100000, 0x200000) == 0x1FF000);
    memset(&map, 0, sizeof(map)); /* room for 4KB, but not on a page */
    CHECK(kam_memmap_add(&map, 0x100800, 0x1000, KAM_MEM_FREE, 0));
    CHECK(kam_memmap_top(&map, 0x1000, 0x100000, 0x40000000) == 0);
}

int main(void) {
    test_acpi();
    test_devpath_names();
    test_devpath_beside();
    test_fat();
    test_mbr();
    test_gpt();
    test_utf();
    test_memmap_top();
    test_console();
    test_sha();
    test_elf();
    test_elf_hostile();
    test_memmap();
    test_config();
    test_config_password();
    test_config_limits();
    test_config_full();
    test_menu_keys();
    test_menu_default();
    test_menu_edit();
    test_edit_keys();
    test_edit_utf8();
    test_edit_full();
    test_edit_scroll();
    test_menu_scroll();
    test_menu_text();
    test_bzimage();
    test_bz_parse();
    test_bz_place();
    test_iso();
    if (fails == 0)
        printf("unittest: all passed\n");
    else
        printf("unittest: %d failures\n", fails);
    return fails != 0;
}
