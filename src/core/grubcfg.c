/* KAM reader for the loopback.cfg of a Linux ISO, see grubcfg.h. Written
 * from the manual of GRUB, "Writing full configuration files directly". */

#include "kam/grubcfg.h"
#include "kam/grublex.h"
#include "kam/menu.h"

#define KAM_GRUB_VARS 64u
#define KAM_GRUB_NAME 40u
#define KAM_GRUB_VALUE 1024u
#define KAM_GRUB_FILES 32u      /* files read in all */
#define KAM_GRUB_POOL 131072u   /* bytes of the files open at a time */
#define KAM_GRUB_DEPTH 24u      /* blocks inside of each other */

typedef struct kam_grub {
    const kam_iso_src_t *src;
    kam_list_t *list;
    kam_lex_t lex;
    int broken; /* the script is no script, or too large */
    kam_u32 depth;
    kam_u32 files;
    kam_usize used; /* of pool */
    kam_u32 vars;
    char name[KAM_GRUB_VARS][KAM_GRUB_NAME];
    char value[KAM_GRUB_VARS][KAM_GRUB_VALUE];
    kam_entry_t *entry; /* its block is running */
    int bad;            /* that entry is not whole */
    kam_u32 menu;       /* the open submenu, 0 = main */
    kam_u32 menus;
    kam_u32 number; /* of the next item of the main menu */
    char line[KAM_CMDLINE_CHARS];
    kam_u8 pool[KAM_GRUB_POOL];
} kam_grub_t;

/* What a block ends with. */
typedef enum kam_term {
    KAM_TERM_NONE,
    KAM_TERM_FILE, /* the end of the file */
    KAM_TERM_BRACE,
    KAM_TERM_ELSE,
    KAM_TERM_ELIF,
    KAM_TERM_FI,
    KAM_TERM_DONE
} kam_term_t;

static kam_grub_t kam_grub;

static kam_term_t kam_block(kam_grub_t *g, int run);

/* ---------------- text ---------------- */

static int kam_same(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static kam_usize kam_length(const char *s) {
    kam_usize n = 0;
    while (s[n])
        n++;
    return n;
}

static int kam_begins(const char *s, const char *with) {
    while (*with && *s == *with) {
        s++;
        with++;
    }
    return *with == 0;
}

static int kam_contains(const char *s, const char *what) {
    for (; *s; s++) {
        if (kam_begins(s, what))
            return 1;
    }
    return 0;
}

/* Append to line. 0 = no room. */
static int kam_append(char *line, const char *s) {
    kam_usize n = kam_length(line), i;
    if (kam_length(s) >= KAM_CMDLINE_CHARS - n)
        return 0;
    for (i = 0; s[i]; i++)
        line[n + i] = s[i];
    line[n + i] = 0;
    return 1;
}

int kam_grubcfg_path_ok(const char *path) {
    for (; *path; path++) {
        if ((kam_u8)*path <= ' ' || *path == '"' || *path == '\'' ||
            *path == '\\' || *path == '$' || *path == '*' || *path == '?')
            return 0;
    }
    return 1;
}

/* ---------------- variables ---------------- */

static const char *kam_var(void *ctx, const char *name) {
    const kam_grub_t *g = (const kam_grub_t *)ctx;
    kam_u32 i;
    for (i = 0; i < g->vars; i++) {
        if (kam_same(g->name[i], name))
            return g->value[i];
    }
    return "";
}

static void kam_copy(char *dst, const char *src) {
    while ((*dst++ = *src++) != 0) {
    }
}

/* A value that does not fit could change what an entry does. */
static void kam_set(kam_grub_t *g, const char *name, const char *value) {
    kam_u32 i = 0;
    if (kam_length(name) >= KAM_GRUB_NAME ||
        kam_length(value) >= KAM_GRUB_VALUE) {
        g->broken = 1;
        return;
    }
    while (i < g->vars && !kam_same(g->name[i], name))
        i++;
    if (i == KAM_GRUB_VARS) {
        g->broken = 1;
        return;
    }
    if (i == g->vars)
        g->vars++;
    kam_copy(g->name[i], name);
    kam_copy(g->value[i], value);
}

/* name=value. 0 = arg is something else. */
static int kam_assign(kam_grub_t *g, const char *arg) {
    char name[KAM_GRUB_NAME];
    kam_usize n = 0;
    while (kam_lex_name(arg[n]) && n + 1 < KAM_GRUB_NAME) {
        name[n] = arg[n];
        n++;
    }
    name[n] = 0;
    if (n == 0 || arg[n] != '=')
        return 0;
    kam_set(g, name, arg + n + 1);
    return 1;
}

/* ---------------- files ---------------- */

/* A path of the script. A device in front of it, such as "($root)", can only
 * be the ISO. */
static kam_usize kam_path(const char *arg, kam_char16 *out, kam_usize cap) {
    kam_usize i, n;
    if (arg[0] == '(') {
        while (*arg && *arg != ')')
            arg++;
        arg += *arg == ')';
    }
    if (arg[0] != '/' || !kam_utf16(out, cap, arg))
        return 0;
    n = kam_strlen16(out);
    for (i = 0; i < n; i++) {
        if (out[i] == '/')
            out[i] = '\\';
    }
    return n;
}

static int kam_lookup(const kam_grub_t *g, const char *arg, kam_node_t *n) {
    kam_char16 path[KAM_PATH_CHARS];
    return kam_path(arg, path, KAM_PATH_CHARS) > 0 &&
           kam_fs_find(g->src->iso, path, n) == KAM_FS_OK;
}

/* The path of the ISO itself is a file on the disk below. */
static int kam_exists(const kam_grub_t *g, const char *arg,
                      kam_node_type_t type) {
    kam_node_t n;
    if (type == KAM_NODE_FILE && kam_same(arg, g->src->path))
        return 1;
    return kam_lookup(g, arg, &n) && n.type == type;
}

/* Run a file. 0 = there is no such file. */
static int kam_run_file(kam_grub_t *g, const char *arg) {
    kam_lex_file_t back = g->lex.file;
    kam_usize used = g->used;
    kam_node_t n;
    if (!kam_lookup(g, arg, &n) || n.type != KAM_NODE_FILE)
        return 0;
    if (n.size > KAM_GRUB_POOL - used || g->files++ >= KAM_GRUB_FILES ||
        kam_fs_read(g->src->iso, &n, 0, g->pool + used, n.size) != KAM_FS_OK) {
        g->broken = 1;
        return 0;
    }
    g->used += (kam_usize)n.size;
    g->lex.file.p = g->pool + used;
    g->lex.file.n = (kam_usize)n.size;
    g->lex.file.at = 0;
    if (kam_block(g, 1) != KAM_TERM_FILE)
        g->broken = 1;
    g->lex.file = back;
    g->used = used;
    return 1;
}

/* ---------------- conditions ---------------- */

/* A test with one operand, such as "-f file". -1 = op is none. */
static int kam_test_unary(const kam_grub_t *g, const char *op,
                          const char *a) {
    if (op[0] != '-' || op[1] == 0 || op[2] != 0)
        return -1;
    switch (op[1]) {
    case 'f':
    case 'e':
    case 's':
        return kam_exists(g, a, KAM_NODE_FILE);
    case 'd':
        return kam_exists(g, a, KAM_NODE_DIR);
    case 'n':
        return a[0] != 0;
    case 'z':
        return a[0] == 0;
    default:
        return -1;
    }
}

/* A comparison of two texts. -1 = op is none. */
static int kam_test_binary(const char *a, const char *op, const char *b) {
    if (kam_same(op, "=") || kam_same(op, "=="))
        return kam_same(a, b);
    return kam_same(op, "!=") ? !kam_same(a, b) : -1;
}

/* One test of "[", from argument *i on. */
static int kam_test_one(const kam_grub_t *g, kam_u32 *i, kam_u32 end) {
    const char *const *a = g->lex.arg + *i;
    kam_u32 left = end - *i, used = 3;
    int is = left >= 3 ? kam_test_binary(a[0], a[1], a[2]) : -1;
    if (is < 0 && left >= 2) {
        used = 2;
        is = kam_test_unary(g, a[0], a[1]);
    }
    if (is < 0) { /* a text alone */
        used = 1;
        is = a[0][0] != 0;
    }
    *i += used;
    return is;
}

static int kam_test_term(const kam_grub_t *g, kam_u32 *i, kam_u32 end) {
    int not = 0;
    while (*i + 1 < end && kam_same(g->lex.arg[*i], "!")) {
        not = !not;
        (*i)++;
    }
    if (*i >= end)
        return 0;
    return kam_test_one(g, i, end) != not;
}

/* Arguments first to the last one, which is "]". What KAM cannot read is
 * false. */
static int kam_test(const kam_grub_t *g, kam_u32 first) {
    kam_u32 i = first, end = g->lex.args;
    int is;
    if (end > first && kam_same(g->lex.arg[end - 1], "]"))
        end--;
    is = kam_test_term(g, &i, end);
    while (i < end) {
        int both = kam_same(g->lex.arg[i], "-a");
        int more;
        if (!both && !kam_same(g->lex.arg[i], "-o"))
            return 0;
        i++;
        more = kam_test_term(g, &i, end);
        is = both ? is && more : is || more;
    }
    return is;
}

/* ---------------- commands ---------------- */

/* The value of "--set=x" or "--set x", 0 = no such option. */
static const char *kam_option(const kam_grub_t *g, const char *option) {
    kam_usize n = kam_length(option);
    kam_u32 i;
    for (i = 1; i < g->lex.args; i++) {
        const char *a = g->lex.arg[i];
        if (!kam_begins(a, option))
            continue;
        if (a[n] == '=')
            return a + n + 1;
        if (a[n] == 0)
            return i + 1 < g->lex.args ? g->lex.arg[i + 1] : "";
    }
    return 0;
}

static int kam_has_arg(const kam_grub_t *g, kam_u32 first, const char *what) {
    kam_u32 i;
    for (i = first; i < g->lex.args; i++) {
        if (kam_same(g->lex.arg[i], what))
            return 1;
    }
    return 0;
}

/* Which disk has a file, a label or a UUID: the ISO, or the one below. */
static int kam_cmd_search(kam_grub_t *g, kam_u32 first) {
    const char *name = kam_option(g, "--set");
    int host = kam_has_arg(g, first, g->src->path);
    if (!host && kam_has_arg(g, first, "--file") &&
        !kam_exists(g, g->lex.arg[g->lex.args - 1], KAM_NODE_FILE))
        return 0;
    if (name)
        kam_set(g, name[0] == 0 || name[0] == '-' ? "root" : name,
                host ? "host" : "iso");
    return 1;
}

/* Only the UUID of the disk below is asked for. An entry with an empty one
 * would wait for a disk that never comes. */
static int kam_cmd_probe(kam_grub_t *g, kam_u32 first) {
    const char *name = kam_option(g, "--set");
    if (!name || !kam_has_arg(g, first, "--fs-uuid"))
        return 0;
    if (!kam_same(g->lex.arg[g->lex.args - 1], "host") || !g->src->uuid[0]) {
        g->broken = 1;
        return 0;
    }
    kam_set(g, name, g->src->uuid);
    return 1;
}

static int kam_cmd_set(kam_grub_t *g, kam_u32 first) {
    return first < g->lex.args && kam_assign(g, g->lex.arg[first]);
}

/* One option. A value with spaces needs quotes for the kernel. */
static int kam_add_option(kam_grub_t *g, const char *arg) {
    const char *quote = kam_contains(arg, " ") ? "\"" : "";
    return (g->line[0] == 0 || kam_append(g->line, " ")) &&
           kam_append(g->line, quote) && kam_append(g->line, arg) &&
           kam_append(g->line, quote);
}

/* Live systems that find their ISO by an option, for entries without it. */
static int kam_name_iso(kam_grub_t *g) {
    static const struct {
        const char *live;
        const char *option;
    } known[] = {{"root=live:", " iso-scan/filename="}, /* dracut */
                 {"boot=live", " findiso="}};           /* live-boot */
    kam_u32 i;
    if (kam_contains(g->line, g->src->path))
        return 1;
    for (i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
        if (kam_contains(g->line, known[i].live))
            return kam_append(g->line, known[i].option) &&
                   kam_append(g->line, g->src->path);
    }
    return 1;
}

static int kam_cmd_linux(kam_grub_t *g, kam_u32 first) {
    kam_char16 path[KAM_PATH_CHARS];
    kam_usize n;
    kam_u32 i;
    int ok = 1;
    if (!g->entry || first >= g->lex.args)
        return 0;
    n = kam_path(g->lex.arg[first], path, KAM_PATH_CHARS);
    g->line[0] = 0;
    for (i = first + 1; ok && i < g->lex.args; i++)
        ok = kam_add_option(g, g->lex.arg[i]);
    ok = ok && n > 0 && kam_name_iso(g);
    if (ok) {
        g->entry->path = kam_list_path(g->list, path, n);
        g->entry->cmdline = kam_list_text(
            g->list, (const kam_u8 *)g->line, kam_length(g->line));
        ok = g->entry->path && g->entry->cmdline;
    }
    g->bad |= !ok;
    return ok;
}

static int kam_cmd_initrd(kam_grub_t *g, kam_u32 first) {
    static kam_char16 paths[KAM_INITRD_MAX * KAM_PATH_CHARS];
    kam_usize at = 0;
    kam_u32 i;
    if (!g->entry)
        return 0;
    if (g->lex.args - first > KAM_INITRD_MAX)
        g->bad = 1;
    for (i = first; !g->bad && i < g->lex.args; i++) {
        kam_usize n = kam_path(g->lex.arg[i], paths + at, KAM_PATH_CHARS);
        g->bad |= n == 0;
        at += n + 1;
    }
    if (!g->bad && at > 0)
        g->entry->initrd = kam_list_paths(g->list, paths, at);
    g->bad |= !g->entry->initrd;
    return !g->bad;
}

static int kam_cmd_true(kam_grub_t *g, kam_u32 first) {
    (void)g;
    (void)first;
    return 1;
}

static int kam_cmd_source(kam_grub_t *g, kam_u32 first) {
    return first < g->lex.args && kam_run_file(g, g->lex.arg[first]);
}

static int kam_cmd_test(kam_grub_t *g, kam_u32 first) {
    return kam_test(g, first);
}

/* Run the command that starts at argument first. A command that KAM does not
 * have fails: a condition that needs it is false. */
static int kam_command(kam_grub_t *g, kam_u32 first) {
    static const struct {
        const char *name;
        int (*run)(kam_grub_t *g, kam_u32 first);
    } commands[] = {
        {"set", kam_cmd_set},       {"source", kam_cmd_source},
        {"search", kam_cmd_search}, {"probe", kam_cmd_probe},
        {"linux", kam_cmd_linux},   {"linuxefi", kam_cmd_linux},
        {"initrd", kam_cmd_initrd}, {"initrdefi", kam_cmd_initrd},
        {"true", kam_cmd_true},     {"[", kam_cmd_test},
        {"test", kam_cmd_test}};
    kam_u32 i;
    if (first >= g->lex.args)
        return 0;
    for (i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
        if (kam_same(g->lex.arg[first], commands[i].name))
            return commands[i].run(g, first + 1);
    }
    return kam_assign(g, g->lex.arg[first]);
}

/* ---------------- entries ---------------- */

/* The first argument that is no option and no value of one. */
static const char *kam_title(const kam_grub_t *g) {
    static const char *const valued[] = {"--class", "--users", "--hotkey",
                                         "--id"};
    kam_u32 i, k;
    for (i = 1; i < g->lex.args; i++) {
        const char *a = g->lex.arg[i];
        if (!kam_begins(a, "--"))
            return a;
        for (k = 0; k < sizeof(valued) / sizeof(valued[0]); k++)
            i += kam_same(a, valued[k]);
    }
    return "";
}

/* A new entry with the title and the name that "default" may use. */
static kam_entry_t *kam_begin(kam_grub_t *g, kam_entry_kind_t kind) {
    const char *title = kam_title(g), *id = kam_option(g, "--id");
    kam_usize n = kam_length(title);
    kam_entry_t *e = kam_list_add(g->list, kind);
    if (!e)
        return 0;
    if (!id)
        id = title;
    e->label = kam_list_text(g->list, (const kam_u8 *)title,
                             n < KAM_LABEL_CHARS ? n : KAM_LABEL_CHARS - 1);
    e->name = kam_list_text(g->list, (const kam_u8 *)id, kam_length(id));
    e->rank = g->number;
    if (e->label && e->name)
        return e;
    g->list->count--;
    return 0;
}

/* The system of an entry with an initrd has to find the ISO again. */
static int kam_usable(const kam_grub_t *g, const kam_entry_t *e) {
    return !g->bad && e->path[0] != 0 &&
           (e->initrd[0] == 0 || kam_contains(e->cmdline, g->src->path));
}

static void kam_menuentry(kam_grub_t *g, int run) {
    kam_list_place_t place = kam_list_here(g->list);
    kam_entry_t *e = run && !g->entry ? kam_begin(g, KAM_ENTRY_LINUX) : 0;
    kam_term_t end;
    if (e) {
        g->entry = e;
        g->bad = 0;
    }
    end = kam_block(g, e != 0);
    g->broken |= end != KAM_TERM_BRACE;
    if (!e)
        return;
    g->entry = 0;
    e->menu = g->menu;
    g->number += g->menu == 0;
    if (!kam_usable(g, e))
        kam_list_back(g->list, place);
}

/* The menu of KAM has one level below the main one: what is deeper joins
 * that level. */
static void kam_submenu(kam_grub_t *g, int run) {
    int open = run && g->menu == 0 && !g->entry;
    if (open) {
        kam_entry_t *e = kam_begin(g, KAM_ENTRY_MENU);
        run = e != 0;
        open = run;
        if (e)
            e->opens = g->menu = ++g->menus;
    }
    g->broken |= kam_block(g, run) != KAM_TERM_BRACE;
    if (open) {
        g->menu = 0;
        g->number++;
    }
}

/* ---------------- blocks ---------------- */

/* The word is not in quotes. */
static int kam_word_is(const kam_lex_t *x, const char *w) {
    return x->plain && x->args > 0 && kam_same(x->arg[x->args - 1], w);
}

static kam_term_t kam_terminator(const kam_lex_t *x) {
    static const char *const words[] = {"}", "else", "elif", "fi", "done"};
    kam_u32 i;
    for (i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        if (kam_word_is(x, words[i]))
            return (kam_term_t)(KAM_TERM_BRACE + i);
    }
    return KAM_TERM_NONE;
}

/* The rest of a command. 1 = a block follows. */
static int kam_rest(kam_grub_t *g) {
    kam_lex_t *x = &g->lex;
    kam_usize at = x->file.at;
    while (kam_lex_word(x)) {
        if (kam_word_is(x, "{")) {
            x->args--;
            return 1;
        }
        if (kam_word_is(x, "}")) { /* the end of the block around */
            x->args--;
            x->file.at = at;
            return 0;
        }
        at = x->file.at;
    }
    return 0;
}

/* if, elif, else, fi. The first word is read. */
static void kam_if(kam_grub_t *g, int run) {
    int taken = 0;
    kam_term_t end;
    do {
        int is;
        kam_rest(g);
        is = run && !taken && kam_command(g, 1);
        end = kam_block(g, is);
        taken |= is;
    } while (end == KAM_TERM_ELIF && !g->broken);
    if (end == KAM_TERM_ELSE)
        end = kam_block(g, run && !taken);
    g->broken |= end != KAM_TERM_FI;
}

/* A command that is no part of the language, with its arguments. */
static void kam_simple(kam_grub_t *g, int run) {
    int entry = kam_word_is(&g->lex, "menuentry");
    int submenu = kam_word_is(&g->lex, "submenu");
    int block = kam_rest(g);
    if (block && entry) {
        kam_menuentry(g, run);
    } else if (block && submenu) {
        kam_submenu(g, run);
    } else if (block) { /* a function: nothing of use is in one */
        g->broken |= kam_block(g, 0) != KAM_TERM_BRACE;
    } else if (run) {
        kam_command(g, 0);
    }
}

/* Loops need commands that KAM does not have. */
static void kam_loop(kam_grub_t *g) {
    kam_rest(g);
    g->broken |= kam_block(g, 0) != KAM_TERM_DONE;
}

static void kam_statement(kam_grub_t *g, int run) {
    const kam_lex_t *x = &g->lex;
    if (kam_word_is(x, "then") || kam_word_is(x, "do"))
        return; /* what follows is a command of its own */
    if (kam_word_is(x, "if"))
        kam_if(g, run);
    else if (kam_word_is(x, "for") || kam_word_is(x, "while") ||
             kam_word_is(x, "until"))
        kam_loop(g);
    else
        kam_simple(g, run);
}

/* Read commands up to the end of the block, and run them. */
static kam_term_t kam_block(kam_grub_t *g, int run) {
    kam_term_t end = KAM_TERM_NONE;
    if (++g->depth > KAM_GRUB_DEPTH)
        g->broken = 1;
    while (end == KAM_TERM_NONE) {
        kam_lex_reset(&g->lex);
        if (g->broken || !kam_lex_command(&g->lex)) {
            end = KAM_TERM_FILE;
        } else if (kam_lex_word(&g->lex)) {
            end = kam_terminator(&g->lex);
            if (end == KAM_TERM_NONE && g->lex.args > 0)
                kam_statement(g, run);
        }
        g->broken |= g->lex.broken;
    }
    g->depth--;
    return end;
}

/* ---------------- default entry ---------------- */

/* The first Linux entry of a submenu, or the entry itself. */
static kam_usize kam_inside(const kam_list_t *l, kam_usize i) {
    kam_usize k;
    if (l->entries[i].kind == KAM_ENTRY_LINUX)
        return i;
    for (k = 0; k < l->count; k++) {
        if (l->entries[k].menu == l->entries[i].opens)
            return k;
    }
    return KAM_MENU_STAY;
}

/* "default" is a number in the main menu, a title or an --id. */
static int kam_is_default(const kam_entry_t *e, const char *want) {
    kam_u32 number = 0;
    const char *p = want;
    for (; *p >= '0' && *p <= '9' && number < 1000; p++)
        number = number * 10 + (kam_u32)(*p - '0');
    if (p != want && (*p == 0 || *p == '>'))
        return e->menu == 0 && e->rank == number;
    return want[0] != 0 &&
           (kam_same(e->name, want) || kam_same(e->label, want));
}

static kam_usize kam_find_default(kam_grub_t *g) {
    const kam_list_t *l = g->list;
    const char *want = kam_var(g, "default");
    kam_usize i, hit = KAM_MENU_STAY;
    for (i = 0; i < l->count && hit == KAM_MENU_STAY; i++) {
        if (kam_is_default(&l->entries[i], want))
            hit = kam_inside(l, i);
    }
    for (i = 0; i < l->count && hit == KAM_MENU_STAY; i++)
        hit = kam_inside(l, i);
    return hit;
}

kam_usize kam_grubcfg_read(const kam_iso_src_t *src, kam_list_t *list) {
    kam_grub_t *g = &kam_grub;
    kam_usize i;
    for (i = 0; i < sizeof(*g) - sizeof(g->pool); i++)
        ((kam_u8 *)g)[i] = 0;
    g->src = src;
    g->list = list;
    g->lex.var = kam_var;
    g->lex.ctx = g;
    kam_set(g, "iso_path", src->path);
    kam_set(g, "grub_platform", src->platform);
    kam_set(g, "grub_cpu", src->cpu);
    kam_set(g, "root", "iso");
    if (!kam_run_file(g, "/boot/grub/loopback.cfg"))
        kam_run_file(g, "/boot/grub2/loopback.cfg");
    if (g->broken)
        list->count = 0; /* half a menu would hide what is missing */
    return kam_find_default(g);
}
