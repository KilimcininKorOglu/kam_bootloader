/* KAM.INI parser. Single pass over lines, no allocation, bounded copies.
 * Fills the config struct: entries with a non-empty path survive. */

#include "kam/config.h"

#define KAM_TIMEOUT_DEFAULT 5u
#define KAM_TIMEOUT_MAX 60u
#define KAM_NUMBER_MAX 9999u

typedef struct kam_text {
    const kam_u8 *p;
    kam_usize n;
} kam_text_t;

typedef enum kam_scope {
    KAM_SCOPE_GLOBAL,
    KAM_SCOPE_ENTRY,
    KAM_SCOPE_IGNORED /* unknown section, or no room for the entry */
} kam_scope_t;

typedef struct kam_parser {
    kam_config_t *cfg;
    kam_scope_t scope;
    int salt_seen;
    kam_u32 menu;  /* where new entries go, 0 = main */
    kam_u32 menus; /* submenus so far */
} kam_parser_t;

static int kam_is_space(kam_u8 c) {
    return c == ' ' || c == '\t';
}

static int kam_is_eol(kam_u8 c) {
    return c == '\n' || c == '\r';
}

static kam_u8 kam_lower(kam_u8 c) {
    return (kam_u8)(c >= 'A' && c <= 'Z' ? c + 32 : c);
}

/* t starts with the lower-case word w, letter case ignored. */
static int kam_starts(kam_text_t t, const char *w) {
    kam_usize i;
    for (i = 0; w[i]; i++) {
        if (i >= t.n || kam_lower(t.p[i]) != (kam_u8)w[i])
            return 0;
    }
    return 1;
}

static int kam_word_eq(kam_text_t t, const char *w) {
    kam_usize n = 0;
    while (w[n])
        n++;
    return t.n == n && kam_starts(t, w);
}

static kam_text_t kam_trim(kam_text_t t) {
    while (t.n > 0 && kam_is_space(t.p[0])) {
        t.p++;
        t.n--;
    }
    while (t.n > 0 && kam_is_space(t.p[t.n - 1]))
        t.n--;
    return t;
}

/* Cut the first word off t and return it. */
static kam_text_t kam_take_word(kam_text_t *t) {
    kam_text_t w = *t;
    w.n = 0;
    while (w.n < t->n && !kam_is_space(t->p[w.n]))
        w.n++;
    t->p += w.n;
    t->n -= w.n;
    *t = kam_trim(*t);
    return w;
}

/* Leading digits, capped. 0 = no digit there. */
static int kam_parse_uint(kam_text_t t, kam_usize *out) {
    kam_usize v = 0, i;
    for (i = 0; i < t.n && t.p[i] >= '0' && t.p[i] <= '9'; i++) {
        v = v * 10 + (kam_usize)(t.p[i] - '0');
        if (v > KAM_NUMBER_MAX)
            v = KAM_NUMBER_MAX;
    }
    if (i == 0)
        return 0;
    *out = v;
    return 1;
}

/* Copy a value that fits with its terminator. 0 = it does not fit. */
static int kam_copy_text(char *dst, kam_usize cap, kam_text_t t) {
    kam_usize i;
    if (t.n == 0 || t.n >= cap)
        return 0;
    for (i = 0; i < t.n; i++)
        dst[i] = (char)t.p[i];
    dst[t.n] = 0;
    return 1;
}

/* The texts of an entry. One that does not fit is dropped and counted. */
static void kam_set_text(kam_list_t *l, const char **dst, kam_usize cap,
                         kam_text_t t) {
    const char *s = 0;
    if (t.n == 0 || t.n >= cap)
        l->skipped++;
    else
        s = kam_list_text(l, t.p, t.n);
    if (s)
        *dst = s;
}

static void kam_set_path(kam_list_t *l, const kam_char16 **dst,
                         kam_text_t t) {
    kam_char16 wide[KAM_PATH_CHARS];
    const kam_char16 *s;
    kam_usize i;
    if (t.n == 0 || t.n + 2 > KAM_PATH_CHARS) {
        l->skipped++;
        return;
    }
    for (i = 0; i < t.n; i++)
        wide[i] = t.p[i];
    s = kam_list_path(l, wide, t.n);
    if (s)
        *dst = s;
}

static int kam_hex_val(kam_u8 c) {
    c = kam_lower(c);
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return -1;
}

/* Exactly 64 hex digits -> 32 bytes. */
static int kam_parse_hash(kam_u8 *out, kam_text_t t) {
    kam_usize i;
    if (t.n != 64)
        return 0;
    for (i = 0; i < 32; i++) {
        int hi = kam_hex_val(t.p[i * 2]);
        int lo = kam_hex_val(t.p[i * 2 + 1]);
        if (hi < 0 || lo < 0)
            return 0;
        out[i] = (kam_u8)((hi << 4) | lo);
    }
    return 1;
}

/* Every key that starts with "password": a misspelled one is an error. */
static void kam_password_key(kam_parser_t *ps, kam_text_t key,
                             kam_text_t val) {
    kam_config_t *cfg = ps->cfg;
    if (kam_word_eq(key, "password_salt") &&
        kam_copy_text(cfg->pw_salt, KAM_SALT_CHARS, val))
        ps->salt_seen = 1;
    else if (kam_word_eq(key, "password_hash") &&
             kam_parse_hash(cfg->pw_hash, val))
        cfg->has_pw = 1;
    else
        cfg->pw_error = 1;
}

static void kam_global_key(kam_config_t *cfg, kam_text_t key, kam_text_t val) {
    kam_usize v = 0;
    if (kam_word_eq(key, "timeout")) {
        if (!kam_parse_uint(val, &v))
            cfg->list.skipped++;
        else
            cfg->timeout = v > KAM_TIMEOUT_MAX ? KAM_TIMEOUT_MAX : v;
    } else if (kam_word_eq(key, "default")) {
        if (!kam_parse_uint(val, &v) || v == 0)
            cfg->list.skipped++;
        else
            cfg->def = v - 1;
    }
}

static void kam_entry_key(kam_list_t *l, kam_text_t key, kam_text_t val) {
    kam_entry_t *e = &l->entries[l->count - 1];
    if (kam_word_eq(key, "label"))
        kam_set_text(l, &e->label, KAM_LABEL_CHARS, val);
    else if (kam_word_eq(key, "path"))
        kam_set_path(l, &e->path, val);
    else if (kam_word_eq(key, "initrd"))
        kam_set_path(l, &e->initrd, val);
    else if (kam_word_eq(key, "cmdline"))
        kam_set_text(l, &e->cmdline, KAM_CMDLINE_CHARS, val);
    else if (kam_word_eq(key, "volume"))
        kam_set_text(l, &e->volume, KAM_VOLUME_CHARS, val);
}

static void kam_clear(void *p, kam_usize n) {
    kam_usize i;
    for (i = 0; i < n; i++)
        ((kam_u8 *)p)[i] = 0;
}

/* Drop the last entry when it has no path. A submenu needs none. */
static void kam_end_entry(kam_list_t *l) {
    const kam_entry_t *e;
    if (l->count == 0)
        return;
    e = &l->entries[l->count - 1];
    if (e->kind != KAM_ENTRY_MENU && e->path[0] == 0)
        l->count--;
}

static int kam_section_kind(kam_text_t name, kam_entry_kind_t *kind) {
    if (kam_word_eq(name, "kernel"))
        *kind = KAM_ENTRY_ELF;
    else if (kam_word_eq(name, "chain"))
        *kind = KAM_ENTRY_EFI;
    else if (kam_word_eq(name, "iso"))
        *kind = KAM_ENTRY_ISO;
    else if (kam_word_eq(name, "linux"))
        *kind = KAM_ENTRY_LINUX;
    else if (kam_word_eq(name, "menu"))
        *kind = KAM_ENTRY_MENU;
    else
        return 0;
    return 1;
}

/* Add the entry of a section to the menu it belongs to. */
static void kam_begin_entry(kam_parser_t *ps, kam_entry_kind_t kind) {
    kam_entry_t *e = kam_list_add(&ps->cfg->list, kind);
    if (!e)
        return;
    ps->scope = KAM_SCOPE_ENTRY;
    if (kind == KAM_ENTRY_MENU) {
        e->label = "More";
        e->opens = ++ps->menus;
        ps->menu = e->opens;
    } else {
        e->menu = ps->menu;
    }
}

static void kam_section(kam_parser_t *ps, kam_text_t line) {
    kam_entry_kind_t kind;
    kam_text_t name = {line.p + 1, line.n - 1};

    kam_end_entry(&ps->cfg->list);
    ps->scope = KAM_SCOPE_IGNORED;
    if (name.n == 0 || name.p[name.n - 1] != ']')
        return;
    name.n--;
    if (kam_word_eq(name, "main"))
        ps->menu = 0;
    else if (kam_section_kind(name, &kind))
        kam_begin_entry(ps, kind);
}

static void kam_line(kam_parser_t *ps, kam_text_t line) {
    kam_text_t key;
    if (line.n == 0 || line.p[0] == '#' || line.p[0] == ';')
        return;
    if (line.p[0] == '[') {
        kam_section(ps, line);
        return;
    }
    key = kam_take_word(&line);
    if (kam_starts(key, "password"))
        kam_password_key(ps, key, line);
    else if (ps->scope == KAM_SCOPE_GLOBAL)
        kam_global_key(ps->cfg, key, line);
    else if (ps->scope == KAM_SCOPE_ENTRY)
        kam_entry_key(&ps->cfg->list, key, line);
}

/* A NUL byte means UTF-16 or binary data: no line of it can be trusted,
 * and a password in there would go unseen. */
static int kam_has_nul(kam_text_t t) {
    kam_usize i;
    for (i = 0; i < t.n; i++) {
        if (t.p[i] == 0)
            return 1;
    }
    return 0;
}

void kam_config_parse(const kam_u8 *buf, kam_usize size, kam_config_t *cfg) {
    kam_text_t rest = {buf, size};
    kam_parser_t ps = {cfg, KAM_SCOPE_GLOBAL, 0, 0, 0};

    kam_clear(cfg, sizeof(*cfg));
    cfg->timeout = KAM_TIMEOUT_DEFAULT;
    cfg->pw_error = kam_has_nul(rest);
    if (kam_starts(rest, "\xEF\xBB\xBF")) { /* UTF-8 byte order mark */
        rest.p += 3;
        rest.n -= 3;
    }
    while (rest.n > 0) {
        kam_text_t line = {rest.p, 0};
        while (line.n < rest.n && !kam_is_eol(line.p[line.n]))
            line.n++;
        rest.p += line.n;
        rest.n -= line.n;
        if (rest.n > 0) { /* skip the line end itself */
            rest.p++;
            rest.n--;
        }
        kam_line(&ps, kam_trim(line));
    }
    kam_end_entry(&cfg->list);
    if (ps.salt_seen && !cfg->has_pw)
        cfg->pw_error = 1; /* a lock was wanted, but no hash came */
}
