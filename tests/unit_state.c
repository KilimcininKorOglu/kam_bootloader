/* Host tests of the remembered entries (src/core/state.c), the recovery
 * entries (recovery.c) and the volume part of a device path (devpath.h).
 * The expected values come from the format in state.h, from the command line
 * rules of the Linux kernel and from the device path nodes of the UEFI
 * specification. */

#include <stdio.h>
#include <string.h>

#include "kam/bls.h"
#include "kam/config.h"
#include "kam/devpath.h"
#include "kam/menu.h"
#include "kam/state.h"

static int fails;

#define CHECK(c)                                                           \
    do {                                                                   \
        if (!(c)) {                                                        \
            printf("FAIL %d: %s\n", __LINE__, #c);                         \
            fails++;                                                       \
        }                                                                  \
    } while (0)

static kam_config_t cfg;
static kam_u8 file[KAM_STATE_BYTES + 1];

#define THREE "[linux]\nlabel A\npath /a\ncmdline root=1\n"                \
              "[chain]\nlabel B\npath /b\n"                                \
              "[menu]\nlabel M\n[linux]\nlabel C\npath /c\n"

/* A: 0, B: 1, M: 2, C: 3 */
static void parse(const char *ini) {
    kam_usize i;
    kam_config_parse((const kam_u8 *)ini, strlen(ini), &cfg);
    for (i = 0; i < cfg.list.count; i++)
        kam_state_id(&cfg.list.entries[i], "disk", 4);
}

static void blank_file(void) {
    memset(file, 0, sizeof(file));
    memcpy(file, "KAMSTATE", 8); /* what the installer writes */
}

/* One start of the machine: read the file, start entry i, write the file.
 * Returns 1 when the file had to be written. */
static int boot(kam_usize i) {
    kam_state_t s;
    kam_state_read(&s, file, KAM_STATE_BYTES);
    if (!kam_state_note(&s, &cfg.list.entries[i]))
        return 0;
    kam_state_write(&s, file);
    return 1;
}

static void look(const char *ini) {
    kam_state_t s;
    parse(ini);
    kam_state_read(&s, file, KAM_STATE_BYTES);
    kam_state_mark(&s, &cfg.list);
}

static kam_mark_t mark(kam_usize i) {
    return cfg.list.entries[i].mark;
}

static void test_marks(void) {
    parse(THREE);
    blank_file();
    look(THREE);
    CHECK(mark(0) == KAM_MARK_NONE && mark(1) == KAM_MARK_NONE);
    CHECK(boot(0) == 1);
    CHECK(boot(0) == 0); /* the same again: nothing to write */
    look(THREE);
    CHECK(mark(0) == KAM_MARK_LAST && mark(1) == KAM_MARK_NONE);
    CHECK(boot(3) == 1);
    CHECK(boot(3) == 0);
    look(THREE);
    CHECK(mark(3) == KAM_MARK_LAST && mark(0) == KAM_MARK_BEFORE);
    CHECK(boot(0) == 1); /* back again: the two change places */
    look(THREE);
    CHECK(mark(0) == KAM_MARK_LAST && mark(3) == KAM_MARK_BEFORE);
}

/* A new kernel in front must not move the marks. */
static void test_marks_stay(void) {
    parse(THREE);
    blank_file();
    CHECK(boot(1) == 1);
    look("[linux]\nlabel New\npath /new\n[chain]\nlabel B\npath /b\n");
    CHECK(mark(0) == KAM_MARK_NONE && mark(1) == KAM_MARK_LAST);
    look("[linux]\nlabel A\npath /a\n"); /* it is gone */
    CHECK(mark(0) == KAM_MARK_NONE);
}

static void test_id(void) {
    kam_entry_t a, b;
    parse(THREE);
    a = cfg.list.entries[0];
    b = a;
    kam_state_id(&b, "disc", 4); /* another volume */
    CHECK(memcmp(a.id, b.id, KAM_ID_BYTES) != 0);
    b = a;
    b.name = "entry-2"; /* two BLS entries may share a kernel */
    kam_state_id(&b, "disk", 4);
    CHECK(memcmp(a.id, b.id, KAM_ID_BYTES) != 0);
    a = b;
    b.label = "KAM test (6.12)"; /* the menu tells two kernels apart */
    kam_state_id(&b, "disk", 4);
    CHECK(memcmp(a.id, b.id, KAM_ID_BYTES) == 0);
    /* KAM.INI: the same kernel twice, with other options. */
    parse("[linux]\nlabel A\npath /a\n[linux]\nlabel B\npath /a\n");
    CHECK(memcmp(cfg.list.entries[0].id, cfg.list.entries[1].id,
                 KAM_ID_BYTES) != 0);
}

static void check_unusable(kam_usize n) {
    static const kam_u8 none[KAM_ID_BYTES];
    kam_state_t s;
    kam_state_read(&s, file, n);
    CHECK(!s.usable);
    CHECK(kam_state_note(&s, &cfg.list.entries[0]) == 0);
    CHECK(memcmp(s.last, none, sizeof(none)) == 0);
    CHECK(memcmp(s.before, none, sizeof(none)) == 0);
}

/* A file that is not the one of KAM is never written. */
static void test_other_file(void) {
    parse(THREE);
    blank_file();
    check_unusable(0);
    check_unusable(KAM_STATE_BYTES - 1);
    check_unusable(KAM_STATE_BYTES + 1);
    file[0] = 'k';
    check_unusable(KAM_STATE_BYTES);
    memset(file, 0, sizeof(file));
    check_unusable(KAM_STATE_BYTES);
}

/* Every damaged byte: nothing is remembered, and the menu still works. */
static void test_damage(void) {
    kam_usize i;
    for (i = 0; i < KAM_STATE_BYTES; i++) {
        parse(THREE);
        blank_file();
        CHECK(boot(0) == 1 && boot(1) == 1);
        file[i] ^= 0x20;
        look("default saved\n" THREE);
        CHECK(mark(0) == KAM_MARK_NONE && mark(1) == KAM_MARK_NONE);
        CHECK(kam_state_default(&cfg) == 0);
    }
}

static void test_default(void) {
    parse(THREE);
    blank_file();
    look("default saved\n" THREE);
    CHECK(kam_state_default(&cfg) == 0); /* nothing yet: the first one */
    CHECK(boot(3) == 1);
    look("default saved\n" THREE); /* it is in a submenu */
    CHECK(kam_state_default(&cfg) == 3);
    look("default 2\n" THREE); /* without "saved" only the mark is there */
    CHECK(mark(3) == KAM_MARK_LAST && kam_state_default(&cfg) == 1);
    look("default 2\ndefault saved\n[linux]\npath /x\n[linux]\npath /y\n");
    CHECK(kam_state_default(&cfg) == 1); /* it is gone: the number counts */
}

/* ---------------- recovery ---------------- */

static const char *line(const char *cmdline, const char *words) {
    static char out[80];
    memset(out, 'Z', sizeof(out));
    return kam_recovery_line(out, 40, cmdline, words) ? out : "too long";
}

static void test_recovery_line(void) {
    const char *w = "single nomodeset";
    CHECK(!strcmp(line("root=/dev/a ro quiet splash", w),
                  "root=/dev/a ro single nomodeset"));
    CHECK(!strcmp(line("  rhgb  ro   splash=silent ", w),
                  "ro single nomodeset"));
    CHECK(!strcmp(line("", w), "single nomodeset"));
    CHECK(!strcmp(line("ro quietly", w), "ro quietly single nomodeset"));
    CHECK(!strcmp(line("ro -- quiet-init", w),
                  "ro single nomodeset -- quiet-init"));
    /* The kernel keeps spaces in quotes together. */
    CHECK(!strcmp(line("a=\"x  quiet y\" quiet", "s"), "a=\"x  quiet y\" s"));
    CHECK(!strcmp(line("a=\"x  quiet", "s"), "a=\"x  quiet s"));
    /* 39 characters fit into 40 bytes, 40 do not. */
    CHECK(strlen(line("0123456789012345678901", w)) == 39);
    CHECK(!strcmp(line("01234567890123456789012", w), "too long"));
}

static void test_recovery_menu(void) {
    const kam_list_t *l = &cfg.list;
    parse("[linux]\nlabel A\npath /a\n[kernel]\npath /k\n[linux]\npath /f\n"
          "[chain]\nlabel U\npath /u\n");
    cfg.list.entries[2].rank = KAM_RANK_FOREIGN; /* on another disk */
    cfg.list.entries[3].uki = 1;
    kam_recovery_add(&cfg.list, 0);
    CHECK(l->count == 6);
    CHECK(l->entries[4].kind == KAM_ENTRY_MENU && l->entries[4].menu == 0);
    CHECK(l->entries[5].menu == l->entries[4].opens && l->entries[4].opens);
    CHECK(l->entries[5].recovery && !strcmp(l->entries[5].label, "A"));
    CHECK(!l->entries[0].recovery);

    parse("[chain]\nlabel U\npath /u\n");
    cfg.list.entries[0].uki = 1;
    kam_recovery_add(&cfg.list, 0);
    CHECK(l->count == 1);
    kam_recovery_add(&cfg.list, 1);
    CHECK(l->count == 3 && l->entries[2].recovery);

    /* Its number is not that of a submenu that is there already. */
    parse(THREE);
    kam_recovery_add(&cfg.list, 0);
    CHECK(l->count == 7 && l->entries[4].opens != l->entries[2].opens);
}

/* Recovery is for one start: it does not become the last choice. */
static void test_recovery_state(void) {
    kam_state_t s;
    parse("default saved\n[linux]\npath /a\n[linux]\npath /b\n");
    kam_recovery_add(&cfg.list, 0);
    blank_file();
    CHECK(boot(4) == 0);
    CHECK(boot(1) == 1);
    kam_state_read(&s, file, KAM_STATE_BYTES);
    kam_state_mark(&s, &cfg.list);
    CHECK(mark(1) == KAM_MARK_LAST && mark(4) == KAM_MARK_NONE);
    CHECK(kam_state_default(&cfg) == 1);
}

static void test_recovery_full(void) {
    static char ini[4096];
    kam_usize i, n = 0;
    for (i = 0; i < 126; i++)
        n += (kam_usize)snprintf(ini + n, sizeof(ini) - n,
                                 "[linux]\npath /%d\n", (int)i);
    parse(ini);
    kam_recovery_add(&cfg.list, 0); /* room for the menu and one entry */
    CHECK(cfg.list.count == 128 && cfg.list.entries[127].recovery);
}

/* ---------------- device paths ---------------- */

/* PCI node, then a hard drive node, then the end. */
static void make_path(kam_u8 *p, kam_u8 pci, kam_u8 type, kam_u8 sig_type) {
    memset(p, 0, 52);
    p[0] = 1;
    p[1] = 1;
    p[2] = 6;
    p[5] = pci;
    p[6] = 4;
    p[7] = type; /* 1 = hard drive, 2 = CD */
    p[8] = 42;
    p[10] = 1;
    p[30] = 0xAB; /* signature */
    p[47] = sig_type;
    p[48] = 0x7F;
    p[49] = 0xFF;
    p[50] = 4;
}

static void test_volume(void) {
    kam_u8 a[60] = {0}, b[60] = {0};
    kam_usize n = 0, m = 0;
    const kam_u8 *va, *vb;
    make_path(a, 1, 1, 2);
    make_path(b, 7, 1, 2); /* the same stick in another port */
    va = kam_devpath_volume(a, &n);
    vb = kam_devpath_volume(b, &m);
    CHECK(n == 42 && m == 42 && memcmp(va, vb, n) == 0);
    /* Two logical volumes on one partition are not the same. */
    a[48] = b[48] = 4;
    a[49] = b[49] = 3;
    a[50] = b[50] = 8;
    a[51] = b[51] = 0;
    a[52] = 1;
    b[52] = 2;
    a[56] = b[56] = 0x7F;
    a[57] = b[57] = 0xFF;
    va = kam_devpath_volume(a, &n);
    vb = kam_devpath_volume(b, &m);
    CHECK(n == 50 && m == 50 && memcmp(va, vb, n) != 0);
    make_path(a, 1, 1, 0); /* no signature: the disk counts too */
    CHECK(kam_devpath_volume(a, &n) == a && n == 48);
    make_path(a, 1, 2, 2);
    CHECK(kam_devpath_volume(a, &n) == a && n == 48);
}

int main(void) {
    test_marks();
    test_marks_stay();
    test_id();
    test_other_file();
    test_damage();
    test_default();
    test_recovery_line();
    test_recovery_menu();
    test_recovery_state();
    test_recovery_full();
    test_volume();
    if (fails) {
        printf("unit_state: %d failed\n", fails);
        return 1;
    }
    printf("unit_state: OK\n");
    return 0;
}
