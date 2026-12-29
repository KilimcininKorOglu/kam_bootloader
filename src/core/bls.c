/* KAM boot entries of Linux systems, see bls.h. */

#include "kam/bls.h"
#include "kam/menu.h" /* kam_path_eq */
#include "kam/fs.h"
#include "kam/text.h"

#define KAM_BLS_TEXT 255u    /* longest version, name or key that counts */
#define KAM_RANK_BAD 1u      /* the system marked it as not starting */

typedef enum kam_bls_key {
    KAM_BLS_TITLE,
    KAM_BLS_VERSION,
    KAM_BLS_MACHINE,
    KAM_BLS_SORT_KEY,
    KAM_BLS_LINUX,
    KAM_BLS_EFI,
    KAM_BLS_UKI,
    KAM_BLS_TEXTS, /* the keys above have one value */
    KAM_BLS_INITRD = KAM_BLS_TEXTS,
    KAM_BLS_OPTIONS,
    KAM_BLS_ARCH,
    KAM_BLS_REFUSED /* from here on: KAM cannot do what they ask for */
} kam_bls_key_t;

static const char *const kam_bls_keys[] = {
    "title",  "version",    "machine-id",         "sort-key",
    "linux",  "efi",        "uki",                "initrd",
    "options", "architecture", "devicetree", "devicetree-overlay",
    "uki-url", "profile"};

#define KAM_BLS_KEYS (sizeof(kam_bls_keys) / sizeof(kam_bls_keys[0]))

typedef struct kam_buf {
    char *p;
    kam_usize n;
    kam_usize cap;
    int full;
} kam_buf_t;

/* One entry file while it is read. */
typedef struct kam_snippet {
    kam_text_t text[KAM_BLS_TEXTS];
    int hidden; /* not for this machine */
    int broken; /* something does not fit */
    kam_buf_t options;
    kam_usize initrds;
    kam_usize initrd_n;
    kam_char16 initrd[KAM_INITRD_MAX * KAM_PATH_CHARS];
} kam_snippet_t;

static kam_snippet_t kam_sn;
static char kam_sn_options[KAM_CMDLINE_CHARS];

/* ---------------- text ---------------- */

static void kam_put(kam_buf_t *b, kam_text_t t) {
    kam_usize i;
    if (t.n >= b->cap - b->n) {
        b->full = 1;
        return;
    }
    for (i = 0; i < t.n; i++)
        b->p[b->n++] = (char)t.p[i];
}

static kam_text_t kam_text_of(const char *s) {
    kam_text_t t = {(const kam_u8 *)s, 0};
    while (s[t.n])
        t.n++;
    return t;
}

/* The value of name in grubenv, a file of lines "name=value". GRUB takes a
 * name that is not there as empty. */
static kam_text_t kam_env_value(const kam_bls_src_t *src, kam_text_t name) {
    kam_text_t rest = {src->env, src->env_size};
    kam_text_t none = {0, 0};
    while (rest.n > 0) {
        kam_text_t line = kam_take_line(&rest);
        kam_usize i = 0;
        while (i < name.n && i < line.n && line.p[i] == name.p[i])
            i++;
        if (i == name.n && i < line.n && line.p[i] == '=') {
            line.p += i + 1;
            line.n -= i + 1;
            return line;
        }
    }
    return none;
}

/* The length of a word "$name" at the start of t, 0 = there is none. */
static kam_usize kam_variable(kam_text_t t) {
    kam_usize i = 1;
    if (t.n < 2 || t.p[0] != '$')
        return 0;
    for (; i < t.n && !kam_is_space(t.p[i]); i++) {
        kam_u8 c = kam_lower(t.p[i]);
        if (!(c >= 'a' && c <= 'z') && c != '_' && !kam_is_digit(c))
            return 0;
    }
    return i > 1 ? i : 0;
}

/* Append val. Fedora and RHEL write words like $kernelopts for GRUB. */
static void kam_put_expanded(kam_buf_t *b, const kam_bls_src_t *src,
                             kam_text_t val) {
    kam_usize i = 0;
    while (i < val.n) {
        kam_text_t rest = {val.p + i, val.n - i};
        int start = i == 0 || kam_is_space(val.p[i - 1]);
        kam_usize n = start ? kam_variable(rest) : 0;
        kam_text_t piece = {rest.p, 1};
        if (n > 0) {
            piece.p++;
            piece.n = n - 1;
            piece = kam_env_value(src, piece);
        }
        kam_put(b, piece);
        i += n > 0 ? n : 1;
    }
}

/* A path from the root with '\' as separator. Returns its length, 0 = it
 * does not fit. dst has KAM_PATH_CHARS units. */
static kam_usize kam_wide_path(kam_char16 *dst, kam_text_t t) {
    char tmp[KAM_PATH_CHARS * 3 + 1];
    kam_buf_t b = {tmp, 0, sizeof(tmp), 0};
    kam_usize i, n;
    if (t.n > 0 && t.p[0] != '/' && t.p[0] != '\\')
        tmp[b.n++] = '\\';
    kam_put(&b, t);
    tmp[b.n] = 0;
    if (t.n == 0 || b.full || !kam_utf16(dst, KAM_PATH_CHARS, tmp))
        return 0;
    n = kam_strlen16(dst);
    for (i = 0; i < n; i++) {
        if (dst[i] == '/')
            dst[i] = '\\';
    }
    return n;
}

/* ---------------- one entry ---------------- */

static void kam_snippet_clear(kam_snippet_t *sn) {
    kam_usize i;
    for (i = 0; i < KAM_BLS_TEXTS; i++)
        sn->text[i].n = 0;
    sn->hidden = 0;
    sn->broken = 0;
    sn->options.p = kam_sn_options;
    sn->options.n = 0;
    sn->options.cap = sizeof(kam_sn_options);
    sn->options.full = 0;
    sn->initrds = 0;
    sn->initrd_n = 0;
}

static void kam_snippet_initrd(kam_snippet_t *sn, const kam_bls_src_t *src,
                               kam_text_t val) {
    char tmp[KAM_PATH_CHARS * 4];
    kam_buf_t b = {tmp, 0, sizeof(tmp), 0};
    kam_text_t rest;
    kam_put_expanded(&b, src, val);
    rest.p = (const kam_u8 *)tmp;
    rest.n = b.n;
    rest = kam_trim(rest);
    sn->broken |= b.full;
    while (rest.n > 0) {
        kam_text_t word = kam_take_word(&rest);
        kam_usize n = 0;
        if (sn->initrds < KAM_INITRD_MAX)
            n = kam_wide_path(sn->initrd + sn->initrd_n, word);
        if (n == 0) {
            sn->broken = 1;
            return;
        }
        sn->initrds++;
        sn->initrd_n += n + 1;
    }
}

static void kam_snippet_options(kam_snippet_t *sn, const kam_bls_src_t *src,
                                kam_text_t val) {
    if (sn->options.n > 0)
        kam_put(&sn->options, kam_text_of(" "));
    kam_put_expanded(&sn->options, src, val);
}

static void kam_snippet_line(kam_snippet_t *sn, const kam_bls_src_t *src,
                             kam_text_t line) {
    kam_text_t key = kam_take_word(&line);
    kam_usize i = 0;
    while (i < KAM_BLS_KEYS && !kam_word_eq(key, kam_bls_keys[i]))
        i++;
    if (i < KAM_BLS_TEXTS)
        sn->text[i] = line;
    else if (i == KAM_BLS_INITRD)
        kam_snippet_initrd(sn, src, line);
    else if (i == KAM_BLS_OPTIONS)
        kam_snippet_options(sn, src, line);
    else if (i == KAM_BLS_ARCH)
        sn->hidden |= !kam_word_eq(line, src->arch);
    else if (i < KAM_BLS_KEYS)
        sn->hidden = 1;
}

/* What the entry starts. 0 = nothing that this machine can start. */
static int kam_snippet_kind(const kam_snippet_t *sn, const kam_bls_src_t *src,
                            kam_entry_kind_t *kind, kam_text_t *file) {
    kam_text_t efi = sn->text[KAM_BLS_UKI].n ? sn->text[KAM_BLS_UKI]
                                             : sn->text[KAM_BLS_EFI];
    if (sn->hidden)
        return 0;
    *kind = efi.n ? KAM_ENTRY_EFI : KAM_ENTRY_LINUX;
    *file = efi.n ? efi : sn->text[KAM_BLS_LINUX];
    return file->n > 0 && (efi.n == 0 || src->efi);
}

/* Copy at most max bytes. 0 = no room. */
static int kam_store(kam_list_t *l, const char **dst, kam_text_t t,
                     kam_usize max) {
    if (t.n > 0)
        *dst = kam_list_text(l, t.p, t.n < max ? t.n : max);
    return *dst != 0;
}

/* Where the digits start that end at end. */
static kam_usize kam_before_digits(kam_text_t t, kam_usize end) {
    while (end > 0 && kam_is_digit(t.p[end - 1]))
        end--;
    return end;
}

/* "NAME+LEFT-DONE": the system counts its attempts to start this entry.
 * Returns the length of NAME. *bad = no attempt is left. */
static kam_usize kam_name_count(kam_text_t t, int *bad) {
    kam_usize end = t.n, i = kam_before_digits(t, end);
    if (i > 0 && i < end && t.p[i - 1] == '-') {
        end = i - 1;
        i = kam_before_digits(t, end);
    }
    if (i < 2 || i == end || t.p[i - 1] != '+')
        return t.n;
    *bad = 1;
    for (t.n = i - 1; i < end; i++) {
        if (t.p[i] != '0')
            *bad = 0;
    }
    return t.n;
}

static int kam_store_order(kam_list_t *l, kam_entry_t *e,
                           const kam_snippet_t *sn, kam_text_t name) {
    return kam_store(l, &e->name, name, KAM_BLS_TEXT) &&
           kam_store(l, &e->version, sn->text[KAM_BLS_VERSION],
                     KAM_BLS_TEXT) &&
           kam_store(l, &e->machine, sn->text[KAM_BLS_MACHINE],
                     KAM_BLS_TEXT) &&
           kam_store(l, &e->sort_key, sn->text[KAM_BLS_SORT_KEY],
                     KAM_BLS_TEXT);
}

static int kam_store_files(kam_list_t *l, kam_entry_t *e,
                           const kam_snippet_t *sn, kam_text_t file) {
    kam_char16 path[KAM_PATH_CHARS];
    kam_text_t options = {(const kam_u8 *)sn->options.p, sn->options.n};
    kam_usize n = kam_wide_path(path, file);
    if (n == 0) {
        l->skipped++;
        return 0;
    }
    e->path = kam_list_path(l, path, n);
    if (sn->initrd_n > 0)
        e->initrd = kam_list_paths(l, sn->initrd, sn->initrd_n);
    return e->path && e->initrd &&
           kam_store(l, &e->cmdline, options, KAM_CMDLINE_CHARS);
}

static void kam_store_place(kam_entry_t *e, const kam_bls_src_t *src,
                            int bad) {
    e->dev = src->dev;
    e->volume = src->volume;
    e->vol = src->vol;
    e->rank = (src->foreign ? KAM_RANK_FOREIGN : 0) + (bad ? KAM_RANK_BAD : 0);
}

/* The file name without its suffix and without the count. */
static kam_text_t kam_entry_name(const char *file_name, int *bad) {
    kam_text_t name = kam_text_of(file_name);
    while (name.n > 0 && name.p[name.n - 1] != '.')
        name.n--;
    name.n -= name.n > 0;
    name.n = kam_name_count(name, bad);
    return name;
}

static int kam_snippet_store(const kam_bls_src_t *src, const char *file_name,
                             const kam_snippet_t *sn) {
    kam_list_t *l = src->list;
    kam_usize used = l->used;
    kam_text_t file, name, title = sn->text[KAM_BLS_TITLE];
    kam_entry_kind_t kind;
    kam_entry_t *e;
    int bad = 0;
    if (!kam_snippet_kind(sn, src, &kind, &file))
        return 0;
    if (sn->broken || sn->options.full) {
        l->skipped++;
        return 0;
    }
    name = kam_entry_name(file_name, &bad);
    e = kam_list_add(l, kind);
    if (!e)
        return 0;
    kam_store_place(e, src, bad);
    if (kam_store(l, &e->label, title.n ? title : name, KAM_LABEL_CHARS - 1) &&
        kam_store_order(l, e, sn, name) && kam_store_files(l, e, sn, file))
        return 1;
    l->count--;
    l->used = used;
    return 0; /* the list counted it */
}

int kam_bls_wants(const char *name, const char *suffix) {
    kam_text_t t = kam_text_of(name);
    kam_usize n = kam_text_of(suffix).n;
    if (t.n <= n || name[0] == '.')
        return 0;
    t.p += t.n - n;
    t.n = n;
    return kam_word_eq(t, suffix);
}

static int kam_str_eq(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

/* Two lists of paths, see kam_path_next. */
static int kam_paths_eq(const kam_char16 *a, const kam_char16 *b) {
    while (*a && kam_path_eq(a, b)) {
        a = kam_path_next(a);
        b = kam_path_next(b);
    }
    return *a == *b;
}

/* Both come from the same file, or from two that start the same. */
static int kam_same_start(const kam_entry_t *a, const kam_entry_t *b) {
    return a->dev == b->dev && a->vol == b->vol && a->rank == b->rank &&
           kam_str_eq(a->name, b->name) && kam_path_eq(a->path, b->path) &&
           kam_paths_eq(a->initrd, b->initrd) &&
           kam_str_eq(a->cmdline, b->cmdline);
}

/* The last entry is there already: the subvolume "boot" at the top of a btrfs
 * volume is also the directory /boot of the top. */
static int kam_bls_twice(const kam_list_t *l) {
    const kam_entry_t *last = &l->entries[l->count - 1], *e;
    for (e = l->entries; e < last; e++) {
        if (kam_same_start(e, last))
            return 1;
    }
    return 0;
}

int kam_bls_add(const kam_bls_src_t *src, const char *name, const kam_u8 *buf,
                kam_usize n) {
    kam_text_t rest = {buf, n};
    kam_usize used = src->list->used;
    kam_snippet_clear(&kam_sn);
    if (kam_has_nul(rest))
        return 0;
    while (rest.n > 0) {
        kam_text_t line = kam_take_line(&rest);
        if (line.n > 0 && line.p[0] != '#')
            kam_snippet_line(&kam_sn, src, line);
    }
    if (!kam_snippet_store(src, name, &kam_sn))
        return 0;
    if (!kam_bls_twice(src->list))
        return 1;
    src->list->count--;
    src->list->used = used;
    return 0;
}

/* ---------------- kernels in one file ---------------- */

static kam_text_t kam_unquote(kam_text_t t) {
    if (t.n >= 2 && (t.p[0] == '"' || t.p[0] == '\'') &&
        t.p[t.n - 1] == t.p[0]) {
        t.p++;
        t.n -= 2;
    }
    return t;
}

/* A line KEY=value of os-release. IMAGE_ID counts more than ID. */
static void kam_osrel_line(kam_snippet_t *sn, kam_text_t line, int *image) {
    kam_text_t key = {line.p, 0}, val;
    while (key.n < line.n && line.p[key.n] != '=')
        key.n++;
    if (key.n == line.n)
        return;
    val.p = line.p + key.n + 1;
    val.n = line.n - key.n - 1;
    val = kam_unquote(val);
    if (kam_word_eq(key, "pretty_name"))
        sn->text[KAM_BLS_TITLE] = val;
    else if (kam_word_eq(key, "version_id"))
        sn->text[KAM_BLS_VERSION] = val;
    else if (kam_word_eq(key, "image_id"))
        *image = 1;
    if (kam_word_eq(key, "image_id") || (kam_word_eq(key, "id") && !*image))
        sn->text[KAM_BLS_SORT_KEY] = val;
}

/* Sections are padded with NUL bytes. */
static kam_text_t kam_until_nul(const kam_u8 *p, kam_usize n) {
    kam_text_t t = {p, 0};
    while (t.n < n && p[t.n])
        t.n++;
    return t;
}

/* KAM.INI or a snippet names the file of the last entry already. */
static int kam_uki_twice(const kam_list_t *l) {
    const kam_entry_t *last = &l->entries[l->count - 1], *e;
    for (e = l->entries; e < last; e++) {
        if (e->dev == last->dev && kam_path_eq(e->path, last->path))
            return 1;
    }
    return 0;
}

int kam_uki_add(const kam_bls_src_t *src, const char *name, const char *path,
                const kam_u8 *osrel, kam_usize osrel_n, const kam_u8 *uname,
                kam_usize uname_n) {
    kam_text_t rest = kam_until_nul(osrel, osrel_n);
    kam_text_t release = kam_until_nul(uname, uname_n);
    kam_usize used = src->list->used;
    int image = 0;
    kam_snippet_clear(&kam_sn);
    while (rest.n > 0)
        kam_osrel_line(&kam_sn, kam_take_line(&rest), &image);
    release = kam_take_line(&release);
    /* Two kernels of one system differ in this alone. */
    if (release.n > 0)
        kam_sn.text[KAM_BLS_VERSION] = release;
    kam_sn.text[KAM_BLS_UKI] = kam_text_of(path);
    if (!kam_snippet_store(src, name, &kam_sn))
        return 0;
    if (!kam_uki_twice(src->list)) {
        src->list->entries[src->list->count - 1].uki = 1;
        return 1;
    }
    src->list->count--;
    src->list->used = used;
    return 0;
}

/* ---------------- order ---------------- */

static int kam_text_cmp(const char *a, const char *b) {
    kam_usize i = 0;
    while (a[i] && a[i] == b[i])
        i++;
    return (int)(kam_u8)a[i] - (int)(kam_u8)b[i];
}

static int kam_key_cmp(const kam_entry_t *a, const kam_entry_t *b) {
    int r;
    if (!a->sort_key[0] || !b->sort_key[0])
        return (b->sort_key[0] != 0) - (a->sort_key[0] != 0);
    r = kam_text_cmp(a->sort_key, b->sort_key);
    if (!r)
        r = kam_text_cmp(a->machine, b->machine);
    return r ? r : kam_version_cmp(b->version, a->version);
}

/* Below 0 = a comes first. */
static int kam_entry_cmp(const kam_entry_t *a, const kam_entry_t *b) {
    int r = (int)a->rank - (int)b->rank;
    if (!r)
        r = kam_key_cmp(a, b);
    return r ? r : kam_version_cmp(b->name, a->name);
}

/* "title (extra)". The title gives way when both do not fit. */
static void kam_label_extend(kam_list_t *l, kam_entry_t *e,
                             const char *extra) {
    char tmp[KAM_LABEL_CHARS];
    kam_buf_t b = {tmp, 0, sizeof(tmp), 0};
    kam_text_t t = kam_text_of(e->label), x = kam_text_of(extra);
    const char *label;
    if (x.n > KAM_LABEL_CHARS / 2)
        x.n = KAM_LABEL_CHARS / 2;
    if (t.n > KAM_LABEL_CHARS - 4 - x.n)
        t.n = KAM_LABEL_CHARS - 4 - x.n;
    kam_put(&b, t);
    kam_put(&b, kam_text_of(" ("));
    kam_put(&b, x);
    kam_put(&b, kam_text_of(")"));
    label = kam_list_text(l, (const kam_u8 *)tmp, b.n);
    if (label)
        e->label = label;
}

static int kam_label_twice(const kam_list_t *l, kam_usize first,
                           kam_usize at) {
    kam_usize i;
    for (i = first; i < l->count; i++) {
        if (i != at &&
            kam_text_cmp(l->entries[i].label, l->entries[at].label) == 0)
            return 1;
    }
    return 0;
}

static void kam_tell_apart(kam_list_t *l, kam_usize first, int by_name) {
    kam_u8 twice[KAM_LIST_MAX];
    kam_usize i;
    for (i = first; i < l->count; i++)
        twice[i] = (kam_u8)kam_label_twice(l, first, i);
    for (i = first; i < l->count; i++) {
        kam_entry_t *e = &l->entries[i];
        const char *extra = by_name ? e->name : e->version;
        if (twice[i] && extra[0])
            kam_label_extend(l, e, extra);
    }
}

void kam_bls_sort(kam_list_t *l, kam_usize first) {
    kam_usize i, at;
    for (i = first + 1; i < l->count; i++) {
        kam_entry_t e = l->entries[i];
        for (at = i; at > first && kam_entry_cmp(&e, &l->entries[at - 1]) < 0;
             at--)
            l->entries[at] = l->entries[at - 1];
        l->entries[at] = e;
    }
    kam_tell_apart(l, first, 0);
    kam_tell_apart(l, first, 1);
}

void kam_bls_foreign_last(kam_list_t *l, kam_usize first) {
    kam_usize left, i = first, k;
    for (left = l->count - first; left > 0; left--) {
        kam_entry_t e = l->entries[i];
        if (!kam_bls_foreign(&e)) {
            i++;
            continue;
        }
        for (k = i; k + 1 < l->count; k++)
            l->entries[k] = l->entries[k + 1];
        l->entries[k] = e;
    }
}
