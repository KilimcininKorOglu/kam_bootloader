/* KAM: ask for the passphrase of an encrypted disk, see unlock.h. */

#include "kam/unlock.h"
#include "kam/menu.h"
#include "kam/sha256.h" /* kam_wipe */
#include "kam/text.h"

#define KAM_UNLOCK_LABEL "Open the encrypted disk "

/* ---------------- typing ---------------- */

/* Take the last character away, which may have several bytes. */
static void kam_passphrase_back(kam_passphrase_t *p) {
    while (p->n > 0) {
        kam_u8 last = p->text[--p->n];
        p->text[p->n] = 0;
        if ((last & 0xC0) != 0x80)
            return;
    }
}

int kam_passphrase_key(kam_passphrase_t *p, kam_u32 key) {
    kam_u8 *out = p->text + p->n;
    if (key == KAM_KEY_BACKSPACE)
        kam_passphrase_back(p);
    if (key < 0x20 || key == 0x7F || key > 0xFFFF ||
        p->n + 3 > KAM_PASS_BYTES)
        return 0;
    if (key < 0x80) {
        out[0] = (kam_u8)key;
        p->n += 1;
    } else if (key < 0x800) {
        out[0] = (kam_u8)(0xC0 | key >> 6);
        out[1] = (kam_u8)(0x80 | (key & 0x3F));
        p->n += 2;
    } else {
        out[0] = (kam_u8)(0xE0 | key >> 12);
        out[1] = (kam_u8)(0x80 | (key >> 6 & 0x3F));
        out[2] = (kam_u8)(0x80 | (key & 0x3F));
        p->n += 3;
    }
    return 1;
}

/* The key that ended the line: Enter, Esc or Tab. */
static kam_u32 kam_passphrase_read(kam_passphrase_t *p, const kam_asker_t *a) {
    p->n = 0;
    for (;;) {
        kam_u32 key = kam_asker_key(a);
        if (key == KAM_KEY_ENTER || key == KAM_KEY_ESC || key == KAM_KEY_TAB)
            return key;
        if (kam_passphrase_key(p, key))
            a->star(a->ctx);
    }
}

/* ---------------- names ---------------- */

static const char *kam_luks_name(const kam_luks_t *l) {
    return l->label[0] ? l->label : l->uuid;
}

/* The name comes from the disk: only plain characters go to the screen. */
static void kam_print_name(const kam_luks_t *l, const kam_asker_t *a) {
    const char *s = kam_luks_name(l);
    char one[2] = {0, 0};
    while (*s) {
        kam_u32 c = kam_show_next(&s);
        one[0] = (char)(c < 0x7F ? c : '?');
        a->print(a->ctx, one);
    }
}

static int kam_same_uuid(const char *a, const char *b) {
    while (*a && kam_lower((kam_u8)*a) == kam_lower((kam_u8)*b)) {
        a++;
        b++;
    }
    return *a == *b;
}

/* ---------------- opening ---------------- */

/* 0 = the user gave up. A new layout starts the line again, because what is
 * there was typed with the old one. */
static int kam_passphrase_ask(kam_passphrase_t *p, const kam_luks_t *l,
                              const kam_asker_t *a) {
    kam_u32 key;
    do {
        kam_asker_layout(a);
        a->print(a->ctx, "Passphrase for ");
        kam_print_name(l, a);
        a->print(a->ctx, " (Esc: skip): ");
        key = kam_passphrase_read(p, a);
        a->print(a->ctx, "\n");
    } while (key == KAM_KEY_TAB);
    return key == KAM_KEY_ENTER;
}

int kam_unlock_ask(kam_luks_t *l, const kam_asker_t *a) {
    static kam_passphrase_t p;
    kam_luks_status_t s = KAM_LUKS_WRONG;
    int tries;
    for (tries = 0; tries < KAM_UNLOCK_TRIES && s == KAM_LUKS_WRONG; tries++) {
        int typed = kam_passphrase_ask(&p, l, a);
        if (typed) {
            a->print(a->ctx, "KAM: opening the disk, please wait\n");
            s = kam_luks_unlock(l, p.text, p.n, a->mem);
        }
        kam_wipe(&p, sizeof(p));
        if (!typed)
            return 0;
        a->print(a->ctx, "KAM: encrypted disk: ");
        a->print(a->ctx, kam_luks_text(s));
        a->print(a->ctx, "\n");
    }
    return s == KAM_LUKS_OK;
}

int kam_unlock_wanted(const kam_config_t *cfg, const kam_luks_t *l) {
    kam_usize i;
    for (i = 0; i < cfg->unlocks; i++) {
        if (kam_same_uuid(cfg->unlock[i], l->uuid))
            return 1;
    }
    return 0;
}

void kam_unlock_add(kam_list_t *list, const kam_luks_t *l) {
    static const char head[] = KAM_UNLOCK_LABEL;
    kam_u8 label[sizeof(head) + KAM_LUKS_LABEL];
    const char *name = kam_luks_name(l), *text;
    kam_usize n, i;
    kam_entry_t *e = kam_list_add(list, KAM_ENTRY_UNLOCK);
    if (!e)
        return;
    for (n = 0; head[n]; n++)
        label[n] = (kam_u8)head[n];
    for (i = 0; name[i]; i++)
        label[n++] = (kam_u8)name[i];
    text = kam_list_text(list, label, n);
    for (i = 0; l->uuid[i]; i++) {
    }
    e->volume = kam_list_text(list, (const kam_u8 *)l->uuid, i);
    if (!text || !e->volume) {
        list->count--;
        return;
    }
    e->label = text;
}

int kam_unlock_opens(const kam_entry_t *e, const kam_luks_t *l) {
    return e->kind == KAM_ENTRY_UNLOCK && kam_same_uuid(e->volume, l->uuid);
}
