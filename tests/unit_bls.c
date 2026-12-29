/* Host tests of the Linux boot entries (src/core/bls.c, version.c, pe.c).
 * The expected values come from the UAPI specifications: UAPI.1 (entries),
 * UAPI.5 (kernels in one file) and UAPI.10 (versions). Built with
 * AddressSanitizer: the last tests feed damaged files. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kam/bls.h"
#include "kam/pe.h"
#include "kam/state.h"

static int fails;

#define CHECK(c)                                                           \
    do {                                                                   \
        if (!(c)) {                                                        \
            printf("FAIL %d: %s\n", __LINE__, #c);                         \
            fails++;                                                       \
        }                                                                  \
    } while (0)

static kam_list_t list;
static kam_bls_src_t src;

static void reset(void) {
    memset(&list, 0, sizeof(list));
    memset(&src, 0, sizeof(src));
    src.list = &list;
    src.arch = "x64";
    src.efi = 1;
    src.volume = "";
}

static int add(const char *name, const char *text) {
    return kam_bls_add(&src, name, (const kam_u8 *)text, strlen(text));
}

/* s is ASCII. */
static int wide_eq(const kam_char16 *w, const char *s) {
    while (*s && *w == (kam_u8)*s) {
        w++;
        s++;
    }
    return *w == (kam_u8)*s;
}

/* ---------------- UAPI.10 ---------------- */

static int sign(int v) {
    return (v > 0) - (v < 0);
}

static void order(const char *a, const char *b, int want) {
    if (sign(kam_version_cmp(a, b)) != want ||
        sign(kam_version_cmp(b, a)) != -want) {
        printf("FAIL: version '%s' against '%s' is not %d\n", a, b, want);
        fails++;
    }
}

/* The examples of the specification. */
static void test_version(void) {
    static const char *const chain[] = {
        "122.1",     "123~rc1-1", "123",     "123-a",   "123-a.1", "123-1",
        "123-1.1",   "123^post1", "123.a-1", "123.1-1", "123a-1",  "124-1"};
    kam_usize i, k, n = sizeof(chain) / sizeof(chain[0]);
    for (i = 0; i < n; i++) {
        for (k = i; k < n; k++)
            order(chain[i], chain[k], i == k ? 0 : -1);
    }
    order("systemd-123", "systemd-123", 0);
    order("bar-123", "foo-123", -1);
    order("123a", "123", 1);
    order("123.a", "123", 1);
    order("123.a", "123.b", -1);
    order("123a", "123.a", 1);
    order("11\xCE\xB1", "11\xCE\xB2", 0);
    order("B", "a", -1);
    order("", "0", -1);
    order("0.", "0", 1);
    order("0.0", "0", 1);
    order("0", "~", 1);
    order("", "~", 1);
    order("1_", "1", 0);
    order("_1", "1", 0);
    order("1_", "1.2", -1);
    order("1_2_3", "1.3.3", 1);
    order("1+", "1", 0);
    order("1+2+3", "1.3.3", 1);
    order("6.9.12", "6.12.1", -1); /* numbers, not text */
    order("99999999999999999999999", "100000000000000000000000", -1);
}

/* ---------------- UAPI.1 ---------------- */

static void test_entry(void) {
    const kam_entry_t *e = &list.entries[0];
    const kam_char16 *p;
    reset();
    /* The example of the specification, with a second initrd. */
    CHECK(add("6a9857a393724b7a981ebb5b8495b9ea-3.8.0-2.fc19.x86_64.conf",
              "# comment\n"
              "title        Fedora 19 (Rawhide)\n"
              "sort-key     fedora\n"
              "machine-id   6a9857a393724b7a981ebb5b8495b9ea\n"
              "version      3.8.0-2.fc19.x86_64\n"
              "options      root=UUID=6d3376e4-fc93-4509-95ec-a21d68011da2 "
              "quiet\n"
              "architecture X64\n"
              "linux        /6a98/3.8.0-2.fc19.x86_64/linux\n"
              "initrd       /6a98/3.8.0-2.fc19.x86_64/initrd\n"
              "initrd       6a98/modules\n"
              "options      extra=\"a  b\"\n"
              "unknown-key  value\n"));
    CHECK(list.count == 1 && list.skipped == 0);
    CHECK(e->kind == KAM_ENTRY_LINUX);
    CHECK(strcmp(e->label, "Fedora 19 (Rawhide)") == 0);
    CHECK(strcmp(e->version, "3.8.0-2.fc19.x86_64") == 0);
    CHECK(strcmp(e->sort_key, "fedora") == 0);
    CHECK(strcmp(e->name, "6a9857a393724b7a981ebb5b8495b9ea-"
                          "3.8.0-2.fc19.x86_64") == 0);
    CHECK(strcmp(e->cmdline,
                 "root=UUID=6d3376e4-fc93-4509-95ec-a21d68011da2 quiet "
                 "extra=\"a  b\"") == 0);
    CHECK(wide_eq(e->path, "\\6a98\\3.8.0-2.fc19.x86_64\\linux"));
    p = e->initrd;
    CHECK(wide_eq(p, "\\6a98\\3.8.0-2.fc19.x86_64\\initrd"));
    p = kam_path_next(p);
    CHECK(wide_eq(p, "\\6a98\\modules"));
    CHECK(kam_path_next(p)[0] == 0);
}

/* Entries that this machine or KAM cannot start are not in the menu. */
static void test_hidden(void) {
    reset();
    CHECK(!add("a.conf", "title no kernel\n"));
    CHECK(!add("a.conf", "linux /k\narchitecture aa64\n"));
    CHECK(!add("a.conf", "linux /k\ndevicetree /board.dtb\n"));
    CHECK(!add("a.conf", "uki-url http://example.com/a.efi\n"));
    CHECK(!add("a.conf", "uki /a.efi\nprofile 1\n"));
    CHECK(!kam_bls_add(&src, "a.conf", (const kam_u8 *)"linux /k\n\0", 10));
    CHECK(list.count == 0);
    CHECK(add("a.conf", "efi /shell.efi\noptions -q\n"));
    CHECK(list.entries[0].kind == KAM_ENTRY_EFI);
    CHECK(strcmp(list.entries[0].cmdline, "-q") == 0);
    src.efi = 0;
    CHECK(!add("a.conf", "efi /shell.efi\n"));
    CHECK(!add("a.conf", "uki /a.efi\n"));
    CHECK(list.count == 1 && list.skipped == 0);
}

/* A whole word like $kernelopts comes from grubenv. */
static void test_variables(void) {
    static const char env[] = "# GRUB Environment Block\n"
                              "saved_entry=x\n"
                              "kernelopts=root=/dev/sda2 ro \n"
                              "tuned_initrd=/tuned.img\n"
                              "######";
    const kam_entry_t *e = &list.entries[0];
    reset();
    src.env = (const kam_u8 *)env;
    src.env_size = sizeof(env) - 1;
    CHECK(add("a.conf", "linux /k\ninitrd /i.img $tuned_initrd\n"
                        "options $kernelopts a=$b $missing $ quiet\n"));
    CHECK(strcmp(e->cmdline, "root=/dev/sda2 ro a=$b  $ quiet") == 0);
    CHECK(wide_eq(e->initrd, "\\i.img"));
    CHECK(wide_eq(kam_path_next(e->initrd), "\\tuned.img"));
    reset();
    CHECK(add("a.conf", "linux /k\ninitrd /i.img $tuned_initrd\n"));
    CHECK(kam_path_next(e->initrd)[0] == 0);
}

/* What does not fit is counted and never started in part. */
static int add_numbered(kam_usize i) {
    char name[32];
    snprintf(name, sizeof(name), "a%u.conf", (unsigned)i);
    return add(name, "linux /k\n");
}

static void test_limits(void) {
    static char text[8192];
    kam_usize used;
    int i;
    reset();
    used = list.used;
    memset(text, 'x', sizeof(text));
    memcpy(text, "linux /k\noptions ", 17);
    text[17 + 4096] = 0; /* one more than fits */
    CHECK(!add("a.conf", text));
    CHECK(list.count == 0 && list.skipped == 1 && list.used == used);
    text[17 + 4095] = 0;
    CHECK(add("a.conf", text));
    CHECK(strlen(list.entries[0].cmdline) == 4095);

    reset();
    memset(text, 'x', sizeof(text));
    memcpy(text, "linux /", 7);
    text[7 + 300] = 0;
    CHECK(!add("a.conf", text));
    CHECK(list.count == 0 && list.skipped == 1 && list.used == 0);
    reset();
    strcpy(text, "linux /k\n");
    for (i = 0; i < 9; i++)
        strcat(text, "initrd /i\n");
    CHECK(!add("a.conf", text));
    CHECK(list.count == 0 && list.skipped == 1 && list.used == 0);
    reset();
    for (i = 0; i < 128; i++)
        CHECK(add_numbered(list.count));
    CHECK(!add_numbered(list.count));
    CHECK(list.count == 128 && list.skipped == 1);
}

/* A btrfs volume with a subvolume "boot" at its top shows the same files
 * below the top and in the subvolume. */
static void test_twice(void) {
    static const char text[] =
        "title A\nlinux /boot/k\ninitrd /boot/i\ninitrd /boot/j\noptions x\n";
    kam_usize used;
    reset();
    CHECK(add("a.conf", text));
    used = list.used;
    CHECK(!add("a.conf", text));
    CHECK(list.count == 1 && list.skipped == 0 && list.used == used);
    /* Whatever starts in another way is another entry. */
    CHECK(add("b.conf", text));
    CHECK(add("a.conf", "title A\nlinux /boot/k\ninitrd /boot/i\n"
                        "initrd /boot/j\noptions y\n"));
    CHECK(add("a.conf", "title A\nlinux /boot/k\ninitrd /boot/i\n"
                        "options x\n"));
    CHECK(add("a.conf", "title A\nlinux /boot/other\ninitrd /boot/i\n"
                        "initrd /boot/j\noptions x\n"));
    CHECK(add("a+0.conf", text)); /* no attempt left */
    src.vol = 1;
    CHECK(add("a.conf", text));
    src.dev = &list;
    CHECK(add("a.conf", text));
    CHECK(list.count == 8 && list.skipped == 0);
}

static void test_names(void) {
    CHECK(kam_bls_wants("a.conf", ".conf"));
    CHECK(kam_bls_wants("A.CONF", ".conf")); /* FAT without long names */
    CHECK(!kam_bls_wants(".a.conf", ".conf"));
    CHECK(!kam_bls_wants(".conf", ".conf"));
    CHECK(!kam_bls_wants("a.conf.bak", ".conf"));
}

/* ---------------- order ---------------- */

static const char *label(int i) {
    return list.entries[i].label;
}

static void test_sort(void) {
    reset();
    list.count = 1; /* an entry of KAM.INI stays where it is */
    list.entries[0].label = "ini";
    list.entries[0].name = "";
    CHECK(add("z-6.9.conf", "title no key old\nlinux /k\n"));
    CHECK(add("z-6.12.conf", "title no key new\nlinux /k\n"));
    CHECK(add("b.conf", "title fed 6.9\nsort-key fedora\nversion 6.9.1\n"
                        "linux /k\n"));
    CHECK(add("a.conf", "title fed 6.12\nsort-key fedora\nversion 6.12.1\n"
                        "linux /k\n"));
    CHECK(add("c.conf", "title deb\nsort-key debian\nversion 1\nlinux /k\n"));
    CHECK(add("d+0-3.conf", "title bad\nsort-key a\nlinux /k\n"));
    CHECK(add("e+2-1.conf", "title counted\nsort-key b\nlinux /k\n"));
    src.foreign = 1;
    CHECK(add("f.conf", "title stick\nsort-key a\nversion 99\nlinux /k\n"));
    kam_bls_sort(&list, 1);
    CHECK(strcmp(label(0), "ini") == 0);
    CHECK(strcmp(label(1), "counted") == 0);
    CHECK(strcmp(label(2), "deb") == 0);
    CHECK(strcmp(label(3), "fed 6.12") == 0);
    CHECK(strcmp(label(4), "fed 6.9") == 0);
    CHECK(strcmp(label(5), "no key new") == 0);
    CHECK(strcmp(label(6), "no key old") == 0);
    CHECK(strcmp(label(7), "bad") == 0);
    CHECK(strcmp(label(8), "stick") == 0); /* another disk comes last */
    CHECK(strcmp(list.entries[1].name, "e") == 0);
}

/* What the scan finds later still comes before the entries of a stick. */
static void test_foreign_last(void) {
    reset();
    src.foreign = 1;
    CHECK(add("a.conf", "title stick 2\nversion 2\nlinux /k\n"));
    CHECK(add("b.conf", "title stick 1\nversion 1\nlinux /k\n"));
    src.foreign = 0;
    CHECK(add("c.conf", "title scanned 1\nlinux /k\n"));
    CHECK(add("d.conf", "title scanned 2\nlinux /k\n"));
    kam_bls_foreign_last(&list, 0);
    CHECK(list.count == 4);
    CHECK(strcmp(label(0), "scanned 1") == 0);
    CHECK(strcmp(label(1), "scanned 2") == 0);
    CHECK(strcmp(label(2), "stick 2") == 0);
    CHECK(strcmp(label(3), "stick 1") == 0);
}

static void test_labels(void) {
    reset();
    CHECK(add("x-2.conf", "title Arch\nversion 2\nlinux /k\n"));
    CHECK(add("x-1.conf", "title Arch\nversion 1\nlinux /k\n"));
    CHECK(add("w-b.conf", "title Same\nversion 5\nlinux /k\n"));
    CHECK(add("w-a.conf", "title Same\nversion 5\nlinux /k\n"));
    CHECK(add("only-name.conf", "linux /k\n"));
    kam_bls_sort(&list, 0);
    CHECK(strcmp(label(0), "Arch (2)") == 0);
    CHECK(strcmp(label(1), "Arch (1)") == 0);
    CHECK(strcmp(label(2), "Same (5) (w-b)") == 0);
    CHECK(strcmp(label(3), "Same (5) (w-a)") == 0);
    CHECK(strcmp(label(4), "only-name") == 0);
}

/* The ID of the entry with this file name, after the list is in order. */
static void id_of(const char *name, kam_u8 *id) {
    kam_usize i;
    kam_bls_sort(&list, 0);
    memset(id, 0, KAM_ID_BYTES);
    for (i = 0; i < list.count; i++) {
        kam_state_id(&list.entries[i], "disk", 4);
        if (strcmp(list.entries[i].name, name) == 0)
            memcpy(id, list.entries[i].id, KAM_ID_BYTES);
    }
}

static int add_uki(const char *name, const char *path, const char *uname) {
    static const char osrel[] = "ID=fedora\nPRETTY_NAME=\"Fedora\"\n";
    return kam_uki_add(&src, name, path, (const kam_u8 *)osrel,
                       sizeof(osrel) - 1, (const kam_u8 *)uname,
                       strlen(uname));
}

/* A kernel update gives the old kernel another label and another place. It
 * must stay the one that KAM remembers. */
static void test_id_stays(void) {
    static const kam_u8 none[KAM_ID_BYTES];
    kam_u8 before[KAM_ID_BYTES], after[KAM_ID_BYTES];
    reset();
    CHECK(add("x-1.conf", "title Arch\nversion 1\nlinux /k1\n"));
    id_of("x-1", before);
    CHECK(strcmp(label(0), "Arch") == 0);
    reset();
    CHECK(add("x-1.conf", "title Arch\nversion 1\nlinux /k1\n"));
    CHECK(add("x-2.conf", "title Arch\nversion 2\nlinux /k2\n"));
    id_of("x-1", after);
    CHECK(strcmp(label(1), "Arch (1)") == 0);
    CHECK(memcmp(before, none, KAM_ID_BYTES) != 0);
    CHECK(memcmp(before, after, KAM_ID_BYTES) == 0);

    reset();
    CHECK(add_uki("f-1.efi", "/EFI/Linux/f-1.efi", "1"));
    id_of("f-1", before);
    reset();
    CHECK(add_uki("f-1.efi", "/EFI/Linux/f-1.efi", "1"));
    CHECK(add_uki("f-2.efi", "/EFI/Linux/f-2.efi", "2"));
    id_of("f-1", after);
    CHECK(strcmp(label(1), "Fedora (1)") == 0);
    CHECK(memcmp(before, none, KAM_ID_BYTES) != 0);
    CHECK(memcmp(before, after, KAM_ID_BYTES) == 0);
}

/* ---------------- UAPI.5 ---------------- */

static void test_uki(void) {
    static const char osrel[] = "NAME=\"Fedora Linux\"\n"
                                "ID=fedora\nVERSION_ID=44\n"
                                "PRETTY_NAME=\"Fedora Linux 44\"\n\0\0junk";
    const kam_entry_t *e = &list.entries[0];
    kam_usize used;
    reset();
    CHECK(kam_uki_add(&src, "f-6.19.efi", "/EFI/Linux/f-6.19.efi",
                      (const kam_u8 *)osrel, sizeof(osrel),
                      (const kam_u8 *)"6.19.10\n", 8));
    CHECK(e->kind == KAM_ENTRY_EFI);
    CHECK(strcmp(e->label, "Fedora Linux 44") == 0);
    CHECK(strcmp(e->sort_key, "fedora") == 0);
    CHECK(strcmp(e->version, "6.19.10") == 0);
    CHECK(e->cmdline[0] == 0); /* it brings its own */
    CHECK(wide_eq(e->path, "\\EFI\\Linux\\f-6.19.efi"));
    /* Neither section: the file name has to do. */
    CHECK(kam_uki_add(&src, "g.efi", "/EFI/Linux/g.efi", 0, 0, 0, 0));
    CHECK(strcmp(list.entries[1].label, "g") == 0);
    /* The menu shows a file once, whoever names it first. */
    used = list.used;
    CHECK(!kam_uki_add(&src, "G.EFI", "/efi/linux/G.EFI", 0, 0, 0, 0));
    CHECK(list.count == 2 && list.used == used && list.skipped == 0);
    src.dev = &src; /* the same path on another volume is another file */
    CHECK(kam_uki_add(&src, "g.efi", "/EFI/Linux/g.efi", 0, 0, 0, 0));
    list.count = 2;
    src.efi = 0;
    CHECK(!kam_uki_add(&src, "g.efi", "/EFI/Linux/g.efi", 0, 0, 0, 0));
    CHECK(list.count == 2);
}

#define PE_SIZE 1024u

typedef struct mem {
    const kam_u8 *p;
    kam_u64 size;
} mem_t;

static int mem_read(void *ctx, kam_u64 at, void *dst, kam_usize n) {
    const mem_t *m = (const mem_t *)ctx;
    if (at > m->size || n > m->size - at)
        return 1;
    memcpy(dst, m->p + at, n);
    return 0;
}

static void put32(kam_u8 *p, kam_u32 v) {
    p[0] = (kam_u8)v;
    p[1] = (kam_u8)(v >> 8);
    p[2] = (kam_u8)(v >> 16);
    p[3] = (kam_u8)(v >> 24);
}

static void pe_section(kam_u8 *pe, int i, const char *name, kam_u32 virt,
                       kam_u32 raw, kam_u32 at) {
    kam_u8 *s = pe + 64 + 24 + 16 + i * 40;
    memcpy(s, name, strlen(name));
    put32(s + 8, virt);
    put32(s + 16, raw);
    put32(s + 20, at);
}

/* Offsets from the PE format specification of Microsoft. */
static void make_pe(kam_u8 *pe) {
    memset(pe, 0, PE_SIZE);
    memcpy(pe, "MZ", 2);
    put32(pe + 60, 64);
    memcpy(pe + 64, "PE\0\0", 4);
    pe[64 + 6] = 4;
    pe[64 + 20] = 16; /* size of the optional header */
    pe_section(pe, 0, ".osrelXY", 5, 512, 512);
    pe_section(pe, 1, ".osrel", 5, 512, 512);
    pe_section(pe, 2, ".profile", 1, 1, 512);
    pe_section(pe, 3, ".cmdline", 1, 1, 512);
}

static int pe_find(kam_u8 *pe, const char *name, kam_u64 *at, kam_u64 *n) {
    mem_t m = {pe, PE_SIZE};
    kam_pe_t h = {mem_read, &m, PE_SIZE, 0, 0};
    return kam_pe_open(&h) && kam_pe_section(&h, name, at, n);
}

static void test_pe(void) {
    static kam_u8 pe[PE_SIZE];
    kam_u64 at = 0, n = 0;
    make_pe(pe);
    CHECK(pe_find(pe, ".osrel", &at, &n) && at == 512 && n == 5);
    CHECK(!pe_find(pe, ".linux", &at, &n));
    CHECK(!pe_find(pe, ".cmdline", &at, &n)); /* of profile 0 alone */
    pe_section(pe, 1, ".osrel", 600, 600, 512); /* ends behind the file */
    CHECK(!pe_find(pe, ".osrel", &at, &n));
    make_pe(pe);
    pe[64 + 6] = 200; /* more sections than the file can hold */
    CHECK(!pe_find(pe, ".osrel", &at, &n));
    make_pe(pe);
    put32(pe + 60, 0xFFFFFFF0u);
    CHECK(!pe_find(pe, ".osrel", &at, &n));
}

/* ---------------- damaged files ---------------- */

static void test_damaged_pe(void) {
    static kam_u8 pe[PE_SIZE];
    int run, i;
    for (run = 0; run < 200000; run++) {
        kam_u64 at = 0, n = 0;
        make_pe(pe);
        for (i = rand() % 4; i >= 0; i--)
            pe[rand() % 264] = (kam_u8)rand();
        if (pe_find(pe, ".osrel", &at, &n))
            CHECK(at <= PE_SIZE && n <= PE_SIZE - at);
    }
}

static void test_damaged_entry(void) {
    static const char *const words[] = {
        "title ", "linux ", "initrd ", "options ", "version ", "sort-key ",
        "machine-id ", "$kernelopts", "$", " ", "\n", "/", "\\", "a", "\xE2",
        "\xF0\x9F", "+0-0", "efi ", "#", "="};
    static char text[600];
    char *exact;
    int run, i;
    reset();
    src.env = (const kam_u8 *)"kernelopts=/abc def";
    src.env_size = 19;
    for (run = 0; run < 100000; run++) {
        text[0] = 0;
        for (i = rand() % 40; i >= 0; i--)
            strcat(text, words[rand() % 20]);
        exact = malloc(strlen(text) + 1); /* ends where ASan looks */
        if (!exact)
            exit(2);
        memcpy(exact, text, strlen(text));
        kam_bls_add(&src, "x+1-1.conf", (const kam_u8 *)exact, strlen(text));
        free(exact);
        if (list.count > 20) {
            kam_bls_sort(&list, 0);
            list.count = 0;
            list.used = 0;
        }
    }
}

int main(void) {
    srand(1);
    test_version();
    test_entry();
    test_hidden();
    test_variables();
    test_limits();
    test_twice();
    test_names();
    test_sort();
    test_foreign_last();
    test_labels();
    test_id_stays();
    test_uki();
    test_pe();
    test_damaged_pe();
    test_damaged_entry();
    if (fails == 0)
        printf("unit_bls: all passed\n");
    else
        printf("unit_bls: %d failures\n", fails);
    return fails != 0;
}
