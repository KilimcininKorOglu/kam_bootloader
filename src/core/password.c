/* KAM: the prompts for passwords, see asker.h and password.h. */

#include "kam/asker.h"
#include "kam/menu.h" /* keys */
#include "kam/password.h"

void kam_asker_layout(const kam_asker_t *a) {
    a->print(a->ctx, "Keyboard: ");
    a->print(a->ctx, kam_keymap_title(a->map));
    a->print(a->ctx, " (Tab: change)\n");
}

kam_u32 kam_asker_key(const kam_asker_t *a) {
    kam_press_t p;
    kam_u32 key;
    do {
        p.key = 0;
        p.code = p.mods = p.plain = 0;
        a->key(a->ctx, &p);
        key = kam_keymap_char(a->map, &p);
    } while (key == 0);
    if (key == KAM_KEY_TAB)
        kam_keymap_next(a->map);
    kam_wipe(&p, sizeof(p));
    return key;
}

/* Read one password with '*' echo. Returns its length. */
static kam_usize kam_password_read(char *pw, const kam_asker_t *a) {
    kam_usize len = 0;
    kam_u32 key = KAM_KEY_TAB;
    do {
        if (key == KAM_KEY_TAB) {
            if (len > 0)
                a->print(a->ctx, "\n");
            len = 0;
            kam_asker_layout(a);
            a->print(a->ctx, "Password: ");
        }
        key = kam_asker_key(a);
        if (kam_password_key_in(pw, &len, key))
            a->star(a->ctx);
    } while (key != KAM_KEY_ENTER);
    return len;
}

int kam_password_ask(const kam_config_t *cfg, const kam_asker_t *a) {
    int tries;
    for (tries = 0; tries < KAM_PW_TRIES; tries++) {
        char pw[KAM_PW_CHARS];
        int ok = kam_password_ok(cfg, pw, kam_password_read(pw, a));
        kam_wipe(pw, sizeof(pw));
        a->print(a->ctx, "\n");
        if (ok)
            return 1;
        a->print(a->ctx, "KAM: wrong password\n");
    }
    return 0;
}
