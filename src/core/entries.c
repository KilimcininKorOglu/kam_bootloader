/* KAM boot entry list. */

#include "kam/entries.h"

static const kam_char16 kam_no_path[1] = {0};

kam_entry_t *kam_list_add(kam_list_t *l, kam_entry_kind_t kind) {
    kam_entry_t *e;
    kam_usize i;
    if (l->count >= KAM_LIST_MAX) {
        l->skipped++;
        return 0;
    }
    e = &l->entries[l->count++];
    e->kind = kind;
    e->path = kam_no_path;
    e->label = "";
    e->initrd = kam_no_path;
    e->cmdline = "";
    e->volume = "";
    e->name = "";
    e->sort_key = "";
    e->machine = "";
    e->version = "";
    e->rank = 0;
    e->dev = 0;
    e->vol = 0;
    e->menu = 0;
    e->opens = 0;
    e->uki = 0;
    e->recovery = 0;
    e->mark = KAM_MARK_NONE;
    for (i = 0; i < KAM_ID_BYTES; i++)
        e->id[i] = 0;
    return e;
}

void kam_list_back(kam_list_t *l, kam_list_place_t p) {
    kam_usize i;
    l->count = p.count;
    l->skipped = p.skipped;
    l->used = p.used;
    for (i = 0; i < l->count; i++)
        l->entries[i].mark = KAM_MARK_NONE;
}

/* units of 16 bits, or 0 when they do not fit. */
static kam_u16 *kam_take(kam_list_t *l, kam_usize units) {
    kam_u16 *p = l->pool + l->used;
    if (units > KAM_LIST_POOL - l->used) {
        l->skipped++;
        return 0;
    }
    l->used += units;
    return p;
}

const char *kam_list_text(kam_list_t *l, const kam_u8 *s, kam_usize n) {
    char *p = (char *)kam_take(l, n / 2 + 1);
    kam_usize i;
    if (!p)
        return 0;
    for (i = 0; i < n; i++)
        p[i] = (char)s[i];
    p[n] = 0;
    return p;
}

const kam_char16 *kam_list_path(kam_list_t *l, const kam_char16 *s,
                                kam_usize n) {
    kam_usize lead = n > 0 && s[0] != '\\' && s[0] != '/';
    kam_char16 *p = kam_take(l, n + lead + 2);
    kam_usize i;
    if (!p)
        return 0;
    if (lead)
        p[0] = '\\';
    for (i = 0; i < n; i++)
        p[lead + i] = (kam_char16)(s[i] == '/' ? '\\' : s[i]);
    p[lead + n] = 0;
    p[lead + n + 1] = 0; /* also a list of one path */
    return p;
}

const kam_char16 *kam_list_paths(kam_list_t *l, const kam_char16 *s,
                                 kam_usize n) {
    kam_char16 *p = kam_take(l, n + 1);
    kam_usize i;
    if (!p)
        return 0;
    for (i = 0; i < n; i++)
        p[i] = s[i];
    p[n] = 0;
    return p;
}
