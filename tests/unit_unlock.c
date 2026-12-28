/* Host tests of the questions for encrypted disks (src/core/unlock.c) and of
 * what the menu does with them. The expected bytes come from UTF-8
 * (RFC 3629), the rest from unlock.h, config.h and menu.h. */

#include <stdio.h>
#include <string.h>

#include "kam/config.h"
#include "kam/menu.h"
#include "kam/recovery.h"
#include "kam/unlock.h"

static int fails;

#define CHECK(c)                                                           \
    do {                                                                   \
        if (!(c)) {                                                        \
            printf("FAIL %d: %s\n", __LINE__, #c);                         \
            fails++;                                                       \
        }                                                                  \
    } while (0)

static kam_config_t cfg;
static kam_passphrase_t pass;

static void parse(const char *ini) {
    kam_config_parse((const kam_u8 *)ini, strlen(ini), &cfg);
}

static int holds(const char *want) {
    return pass.n == strlen(want) && memcmp(pass.text, want, pass.n) == 0;
}

static void test_typing(void) {
    memset(&pass, 0, sizeof(pass));
    CHECK(kam_passphrase_key(&pass, 'a') == 1);
    CHECK(kam_passphrase_key(&pass, 0x15F) == 1);  /* s with cedilla */
    CHECK(kam_passphrase_key(&pass, 0x20AC) == 1); /* euro sign */
    CHECK(holds("a\xC5\x9F\xE2\x82\xAC"));
    CHECK(kam_passphrase_key(&pass, 0) == 0);
    CHECK(kam_passphrase_key(&pass, '\t') == 0);
    CHECK(kam_passphrase_key(&pass, 0x7F) == 0);
    CHECK(holds("a\xC5\x9F\xE2\x82\xAC"));
    /* Backspace takes a whole character. */
    CHECK(kam_passphrase_key(&pass, KAM_KEY_BACKSPACE) == 0);
    CHECK(holds("a\xC5\x9F"));
    kam_passphrase_key(&pass, KAM_KEY_BACKSPACE);
    CHECK(holds("a"));
    kam_passphrase_key(&pass, KAM_KEY_BACKSPACE);
    kam_passphrase_key(&pass, KAM_KEY_BACKSPACE);
    CHECK(pass.n == 0);
}

static void test_long(void) {
    int i;
    memset(&pass, 0, sizeof(pass));
    for (i = 0; i < 2000; i++)
        kam_passphrase_key(&pass, 0x20AC);
    CHECK(pass.n <= KAM_PASS_BYTES && pass.n % 3 == 0 && pass.n > 500);
}

static void test_setting(void) {
    kam_luks_t l;
    memset(&l, 0, sizeof(l));
    strcpy(l.uuid, "0000000a-c0de-424a-9c4b-faec4434d234");
    parse("unlock 0000000A-C0DE-424A-9C4B-FAEC4434D234\n");
    CHECK(cfg.unlocks == 1 && cfg.list.skipped == 0);
    CHECK(kam_unlock_wanted(&cfg, &l));
    parse("unlock 0000000a-c0de-424a-9c4b-faec4434d23\n");
    CHECK(!kam_unlock_wanted(&cfg, &l));
    parse("timeout 3\n");
    CHECK(!kam_unlock_wanted(&cfg, &l));
    parse("unlock 0123456789012345678901234567890123456789\nunlock\n");
    CHECK(cfg.unlocks == 0 && cfg.list.skipped == 2);
    parse("unlock 1\nunlock 2\nunlock 3\nunlock 4\nunlock 5\nunlock 6\n"
          "unlock 7\nunlock 8\nunlock 9\n");
    CHECK(cfg.unlocks == 8 && cfg.list.skipped == 1);
}

static void test_menu(void) {
    kam_list_place_t place;
    kam_luks_t l;
    memset(&l, 0, sizeof(l));
    strcpy(l.uuid, "one");
    strcpy(l.label, "my disk");
    parse("");
    place = kam_list_here(&cfg.list);
    CHECK(kam_menu_empty(&cfg.list));
    kam_unlock_add(&cfg.list, &l);
    /* Nothing starts by itself, but there is something to choose. */
    CHECK(!kam_menu_empty(&cfg.list));
    CHECK(kam_menu_default(&cfg.list, 0) == KAM_MENU_STAY);
    CHECK(strcmp(cfg.list.entries[0].label,
                 "Open the encrypted disk my disk") == 0);
    CHECK(kam_unlock_opens(&cfg.list.entries[0], &l));
    strcpy(l.uuid, "two");
    CHECK(!kam_unlock_opens(&cfg.list.entries[0], &l));
    kam_list_back(&cfg.list, place);
    CHECK(cfg.list.count == 0 && kam_menu_empty(&cfg.list));

    parse("[linux]\nlabel A\npath /a\n");
    place = kam_list_here(&cfg.list);
    l.label[0] = 0;
    kam_unlock_add(&cfg.list, &l);
    kam_recovery_add(&cfg.list, 0);
    CHECK(strcmp(cfg.list.entries[1].label,
                 "Open the encrypted disk two") == 0);
    CHECK(kam_menu_default(&cfg.list, 1) != 1);
    CHECK(cfg.list.count == 4); /* A, disk, recovery menu, A again */
    cfg.list.entries[0].mark = KAM_MARK_LAST;
    kam_list_back(&cfg.list, place);
    CHECK(cfg.list.count == 1);
    CHECK(cfg.list.entries[0].mark == KAM_MARK_NONE);
    CHECK(strcmp(cfg.list.entries[0].label, "A") == 0);
}

int main(void) {
    test_typing();
    test_long();
    test_setting();
    test_menu();
    if (fails) {
        printf("unit_unlock: %d failed\n", fails);
        return 1;
    }
    printf("unit_unlock: OK\n");
    return 0;
}
