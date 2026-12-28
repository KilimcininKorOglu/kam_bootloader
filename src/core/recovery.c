/* KAM: recovery entries, see recovery.h. */

#include "kam/recovery.h"
#include "kam/bls.h"
#include "kam/text.h"

static int kam_recoverable(const kam_entry_t *e, int uki) {
    return !kam_bls_foreign(e) &&
           (e->kind == KAM_ENTRY_LINUX || (uki && e->uki));
}

/* Is there one? *menu is the first number that no submenu has. */
static int kam_recovery_wanted(const kam_list_t *l, int uki, kam_u32 *menu) {
    kam_usize i;
    int any = 0;
    *menu = 1;
    for (i = 0; i < l->count; i++) {
        any |= kam_recoverable(&l->entries[i], uki);
        if (l->entries[i].opens >= *menu)
            *menu = l->entries[i].opens + 1;
    }
    return any;
}

void kam_recovery_add(kam_list_t *l, int uki) {
    kam_usize n = l->count, i;
    kam_u32 menu;
    kam_entry_t *e;
    if (!kam_recovery_wanted(l, uki, &menu) || n + 2 > KAM_LIST_MAX)
        return;
    e = kam_list_add(l, KAM_ENTRY_MENU);
    e->label = "Recovery mode";
    e->opens = menu;
    for (i = 0; i < n && l->count < KAM_LIST_MAX; i++) {
        if (!kam_recoverable(&l->entries[i], uki))
            continue;
        e = kam_list_add(l, l->entries[i].kind);
        *e = l->entries[i];
        e->menu = menu;
        e->recovery = 1;
    }
}

/* ---------------- command line ---------------- */

typedef struct kam_out {
    char *p;
    kam_usize n;
    kam_usize cap;
} kam_out_t;

/* Append a word. 0 = no room for it and the terminator. */
static int kam_out_word(kam_out_t *o, kam_text_t t) {
    kam_usize i;
    if (t.n + 2 > o->cap - o->n)
        return 0;
    if (o->n > 0)
        o->p[o->n++] = ' ';
    for (i = 0; i < t.n; i++)
        o->p[o->n++] = (char)t.p[i];
    o->p[o->n] = 0;
    return 1;
}

/* The next word. A value in quotes may have spaces. */
static kam_text_t kam_next_option(const char **s) {
    kam_text_t t;
    int quoted = 0;
    while (kam_is_space((kam_u8)**s))
        (*s)++;
    t.p = (const kam_u8 *)*s;
    for (t.n = 0; t.p[t.n] && (quoted || !kam_is_space(t.p[t.n])); t.n++)
        quoted ^= t.p[t.n] == '"';
    *s += t.n;
    return t;
}

static int kam_hides_messages(kam_text_t t) {
    return kam_word_eq(t, "quiet") || kam_word_eq(t, "splash") ||
           kam_word_eq(t, "rhgb") || kam_starts(t, "splash=");
}

int kam_recovery_line(char *dst, kam_usize cap, const char *cmdline,
                      const char *words) {
    kam_out_t o = {dst, 0, cap};
    kam_text_t extra = {(const kam_u8 *)words, 0};
    int added = 0, fits = 1;
    while (words[extra.n])
        extra.n++;
    dst[0] = 0;
    while (fits) {
        kam_text_t t = kam_next_option(&cmdline);
        /* What follows "--" is for init alone. */
        if (!added && (t.n == 0 || kam_word_eq(t, "--"))) {
            added = 1;
            fits = kam_out_word(&o, extra);
        }
        if (t.n == 0)
            return fits;
        if (fits && !kam_hides_messages(t))
            fits = kam_out_word(&o, t);
    }
    return 0;
}
