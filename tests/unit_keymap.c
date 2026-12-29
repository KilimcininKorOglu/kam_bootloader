/* Host tests of the keyboard layouts (src/core/keymap.c). The expected
 * characters are those of the Linux console with the keymaps trq, trf, uk,
 * de, fr and es of the package kbd, and what a dead key gives is in the
 * Compose file of X11. What the firmware reports for a key was measured with
 * EDK2 and SeaBIOS. */

#include <stdio.h>
#include <string.h>

#include "kam/asker.h"
#include "kam/config.h"
#include "kam/menu.h"
#include "kam/password.h"

static int fails;

#define CHECK(c)                                                           \
    do {                                                                   \
        if (!(c)) {                                                        \
            printf("FAIL %d: %s\n", __LINE__, #c);                         \
            fails++;                                                       \
        }                                                                  \
    } while (0)

#define SHIFT KAM_MOD_SHIFT
#define ALTGR KAM_MOD_ALTGR
#define CAPS KAM_MOD_CAPS

static kam_keymap_t map;

static void layout(const char *name) {
    kam_text_t t = {(const kam_u8 *)name, strlen(name)};
    memset(&map, 0, sizeof(map));
    CHECK(kam_keymap_find(t) != 0);
    kam_keymap_use(&map, kam_keymap_find(t));
}

/* UEFI: the character of a US keyboard. Shift is not reported with it. */
static kam_u32 uefi(kam_u32 key, kam_u8 mods) {
    kam_press_t p = {key, 0, mods, 0};
    return kam_keymap_char(&map, &p);
}

/* BIOS: the scan code too, and no character with AltGr. */
static kam_u32 bios(kam_u32 key, kam_u8 code, kam_u8 mods) {
    kam_press_t p = {key, code, mods, 0};
    return kam_keymap_char(&map, &p);
}

/* Type a text on a keyboard with US characters on its keys. */
static int types(const char *name, const char *keys, const kam_u32 *want) {
    kam_usize i;
    layout(name);
    for (i = 0; keys[i]; i++) {
        kam_u32 c = uefi((kam_u8)keys[i], 0);
        if (c != want[i]) {
            printf("%s: key %c gives %x, not %x\n", name, keys[i], c, want[i]);
            return 0;
        }
    }
    return want[i] == 0;
}

static void test_layouts(void) {
    static const kam_u32 trq[] = {0x15F, 'i', 0x131, 0x11F, 0xFC, 0xF6, 0xE7,
                                  '.', ',', '*', '-', '"', '1', '0', 0x15E,
                                  0x130, 'I', '\'', '/', '=', '?', '_', ':',
                                  ';', 0xE9, 0};
    static const kam_u32 trf[] = {'f', 'g', 0x11F, 0x131, 'o', 'd', 'r', 'n',
                                  'h', 'p', 'q', 'w', 'u', 'i', 'e', 'a',
                                  0xFC, 't', 'k', 'm', 'l', 'y', 0x15F, 'x',
                                  'j', 0xF6, 'v', 'c', 0xE7, 'z', 's', 'b',
                                  '.', ',', '+', 0};
    static const kam_u32 uk[] = {'"', '@', '#', '~', 0xA3, 'q', '\'', 0xAC,
                                 0};
    static const kam_u32 de[] = {'z', 'y', 0xDF, '?', 0xFC, 0xF6, 0xE4, '#',
                                 '\'', '-', '_', '"', '/', '(', ')', '=', 0};
    static const kam_u32 fr[] = {'a', 'z', 'q', 'w', 'm', ',', ';', ':', '!',
                                 '&', 0xE9, '"', '\'', '(', '-', 0xE8, '_',
                                 0xE7, 0xE0, '1', '0', '.', '?', 0};
    static const kam_u32 es[] = {0xF1, 0xD1, 0xE7, '\'', '?', 0xA1, 0xBF, '-',
                                 '_', '"', '/', 0};
    CHECK(types("trq", ";'i[],./\\-=`10:\"I@&)_+?|~", trq));
    CHECK(types("trf", "qwertyuiop[]asdfghjkl;'\\zxcvbnm,./`", trf));
    CHECK(types("uk", "@\"\\|#q'~", uk));
    CHECK(types("de", "yz-_[;'\\|/?@&*()", de));
    CHECK(types("fr", "qwaz;m,./1234567890!)<M", fr));
    CHECK(types("es", ";:\\-_=+/?@&", es));
}

/* A US keyboard, and an unknown name, change nothing at all. */
static void test_us(void) {
    static const char bad[] = "trqq";
    kam_text_t t = {(const kam_u8 *)bad, 4};
    kam_u32 c;
    CHECK(kam_keymap_find(t) == 0);
    t.n = 0;
    CHECK(kam_keymap_find(t) == 0);
    memset(&map, 0, sizeof(map));
    kam_keymap_use(&map, 0);
    kam_keymap_use(&map, 9999);
    CHECK(strcmp(kam_keymap_title(&map), "US") == 0);
    for (c = 1; c < 0x200; c++)
        CHECK(uefi(c, 0) == c && uefi(c, CAPS) == c && uefi(c, ALTGR) == c);
}

static void test_altgr(void) {
    layout("trq");
    CHECK(uefi('q', ALTGR) == '@');
    CHECK(uefi('7', ALTGR) == '{');
    CHECK(uefi('0', ALTGR) == '}');
    CHECK(uefi('-', ALTGR) == '\\');
    CHECK(uefi('=', ALTGR) == '|');
    CHECK(uefi('e', ALTGR) == 0x20AC);
    CHECK(uefi('d', ALTGR) == 0); /* nothing there */
    /* The BIOS gives no character with AltGr. */
    CHECK(bios(0, 0x10, ALTGR) == '@');
    CHECK(bios(0, 8, ALTGR) == '{');
    layout("de");
    CHECK(uefi('q', ALTGR) == '@');
    CHECK(uefi('-', ALTGR) == '\\');
    layout("fr");
    CHECK(uefi('0', ALTGR) == '@');
    CHECK(uefi('3', ALTGR) == '#');
    layout("es");
    CHECK(uefi('2', ALTGR) == '@');
    CHECK(uefi('1', ALTGR) == '|');
}

static void test_caps(void) {
    layout("trq");
    CHECK(uefi('A', CAPS) == 'A');         /* the firmware did it */
    CHECK(uefi('a', CAPS) == 'a');         /* with Shift */
    CHECK(uefi(';', CAPS) == 0x15E);       /* no letter for the firmware */
    CHECK(uefi(':', CAPS) == 0x15F);
    CHECK(uefi('\'', CAPS) == 0x130);
    CHECK(uefi('I', CAPS) == 'I');
    CHECK(uefi('1', CAPS) == '1');
    CHECK(uefi('.', CAPS) == 0xC7);
    CHECK(uefi('Q', CAPS | ALTGR) == '@');
    CHECK(bios('A', 0x1E, CAPS) == 'A');
    CHECK(bios(';', 0x27, CAPS) == 0x15E);
}

static void test_bios(void) {
    layout("trq");
    /* The character says how Shift was when the key went down. */
    CHECK(bios(';', 0x27, SHIFT) == 0x15F);
    CHECK(bios(':', 0x27, 0) == 0x15E);
    /* The key beside the left Shift key: SeaBIOS calls it a backslash. */
    CHECK(bios('\\', 0x56, 0) == '<');
    CHECK(bios('|', 0x56, SHIFT) == '>');
    CHECK(bios(0, 0x56, ALTGR) == '|');
    CHECK(bios('\\', 0x2B, 0) == ',');
    /* The number block, Enter and the space bar are no part of a layout. */
    CHECK(bios('1', 0x4F, 0) == '1');
    CHECK(bios('/', 0xE0, 0) == '/');
    CHECK(bios(' ', 0x39, 0) == ' ');
    CHECK(bios(KAM_KEY_ENTER, 0x1C, 0) == KAM_KEY_ENTER);
    CHECK(bios(KAM_KEY_UP, 0x48, ALTGR) == KAM_KEY_UP);
    CHECK(bios(0, 0x3B, ALTGR) == 0);
}

/* A dead key gives nothing by itself. Returns what comes after the next key. */
static kam_u32 joined(kam_u32 dead, kam_u32 next_key) {
    kam_u32 first = uefi(dead, 0);
    CHECK(first == 0);
    return uefi(next_key, 0);
}

static void test_dead(void) {
    layout("de");
    CHECK(joined('`', 'a') == 0xE2); /* ^ a */
    CHECK(joined('`', ' ') == '^');
    CHECK(joined('`', '`') == '^');
    CHECK(joined('=', 'e') == 0xE9); /* acute */
    CHECK(joined('+', 'E') == 0xC8); /* grave */
    CHECK(joined('+', ' ') == '`');
    CHECK(joined('=', ' ') == '\'');
    CHECK(joined('`', 'x') == 0); /* do not join */
    CHECK(uefi('x', 0) == 'x');
    CHECK(joined('`', KAM_KEY_BACKSPACE) == 0);
    CHECK(uefi(KAM_KEY_BACKSPACE, 0) == KAM_KEY_BACKSPACE);
    CHECK(joined('`', KAM_KEY_ENTER) == KAM_KEY_ENTER);
    CHECK(uefi('a', 0) == 'a');
    layout("es");
    CHECK(joined('\'', 'o') == 0xF3);
    CHECK(joined('"', 'u') == 0xFC);
    CHECK(uefi('4', ALTGR) == '~');
    layout("fr");
    CHECK(joined('[', 'e') == 0xEA);
    layout("de-nodeadkeys");
    CHECK(uefi('`', 0) == '^');
    CHECK(uefi('a', 0) == 'a');
}

/* A serial line sends characters, not keys. */
static void test_serial(void) {
    kam_press_t p = {';', 0, 0, 1};
    layout("trq");
    CHECK(kam_keymap_char(&map, &p) == ';');
    p.key = 'i';
    CHECK(kam_keymap_char(&map, &p) == 'i');
}

static kam_config_t cfg;

static void parse(const char *ini) {
    kam_config_parse((const kam_u8 *)ini, strlen(ini), &cfg);
}

static void test_setting(void) {
    memset(&map, 0, sizeof(map));
    parse("keyboard trf\n");
    CHECK(cfg.keyboard != 0 && cfg.list.skipped == 0);
    kam_keymap_use(&map, cfg.keyboard);
    CHECK(strcmp(kam_keymap_title(&map), "Turkish F") == 0);
    parse("timeout 3\n");
    CHECK(cfg.keyboard == 0 && cfg.list.skipped == 0);
    kam_keymap_use(&map, cfg.keyboard); /* the one from before stays */
    CHECK(strcmp(kam_keymap_title(&map), "Turkish F") == 0);
    parse("keyboard klingon\n");
    CHECK(cfg.keyboard == 0 && cfg.list.skipped == 1);
    /* What the user chose at the first prompt stays. */
    parse("keyboard trq\n");
    kam_keymap_next(&map);
    CHECK(strcmp(kam_keymap_title(&map), "UK") == 0);
    kam_keymap_use(&map, cfg.keyboard);
    CHECK(strcmp(kam_keymap_title(&map), "UK") == 0);
}

/* A prompt with keys that are there from the beginning. */
typedef struct typist {
    const char *keys;
    char seen[1024];
} typist_t;

static void see(void *ctx, const char *text) {
    typist_t *t = (typist_t *)ctx;
    CHECK(strlen(t->seen) + strlen(text) < sizeof(t->seen));
    strcat(t->seen, text);
}

static void star(void *ctx) {
    see(ctx, "*");
}

static void next(void *ctx, kam_press_t *p) {
    typist_t *t = (typist_t *)ctx;
    CHECK(*t->keys != 0);
    p->key = *t->keys ? (kam_u8)*t->keys++ : KAM_KEY_ENTER;
}

/* The digest of "ab" with the salt "s", from sha256sum. */
#define INI_AB "password_salt s\npassword_hash " \
    "ebecac3dbb3428c344df1b9e9656e0648db6b480513e8c763a69b5f0675465d3\n"

static int ask(typist_t *t, const char *keys) {
    kam_asker_t a = {t, see, star, next, &map, 0};
    memset(&map, 0, sizeof(map));
    memset(t, 0, sizeof(*t));
    t->keys = keys;
    return kam_password_ask(&cfg, &a);
}

static void test_password(void) {
    static typist_t t;
    parse(INI_AB);
    CHECK(cfg.has_pw);
    CHECK(ask(&t, "ab\r") == 1);
    CHECK(strcmp(t.seen, "Keyboard: US (Tab: change)\nPassword: **\n") == 0);
    /* Tab starts the line again, and it is no try. */
    CHECK(ask(&t, "x\r" "xx\tab\r") == 1);
    CHECK(strstr(t.seen, "Password: **\nKeyboard: Turkish Q") != 0);
    CHECK(ask(&t, "\t\tfn\r" "fb\r" "ab\r") == 0);
    CHECK(ask(&t, "x\ry\rz\rab\r") == 0);
    CHECK(strcmp(t.keys, "ab\r") == 0); /* no fourth try */
}

int main(void) {
    test_layouts();
    test_us();
    test_altgr();
    test_caps();
    test_bios();
    test_dead();
    test_serial();
    test_setting();
    test_password();
    if (fails) {
        printf("unit_keymap: %d failed\n", fails);
        return 1;
    }
    printf("unit_keymap: OK\n");
    return 0;
}
