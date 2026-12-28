/* KAM: the words of a GRUB script, see grublex.h. */

#include "kam/grublex.h"

#define KAM_LEX_NAME 40u

/* The next byte, 0 at the end. A NUL byte ends the file too. */
static char kam_peek(const kam_lex_t *x) {
    return x->file.at < x->file.n ? (char)x->file.p[x->file.at] : 0;
}

static char kam_take(kam_lex_t *x) {
    char c = kam_peek(x);
    if (c)
        x->file.at++;
    return c;
}

static int kam_blank(char c) {
    return c == ' ' || c == '\t' || c == '\r';
}

static int kam_ends_command(char c) {
    return c == 0 || c == '\n' || c == ';';
}

int kam_lex_name(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

void kam_lex_reset(kam_lex_t *x) {
    x->args = 0;
    x->used = 0;
    x->plain = 0;
}

/* A backslash at the end of a line joins it with the next one. */
static int kam_joined(const kam_lex_t *x) {
    return kam_peek(x) == '\\' && x->file.at + 1 < x->file.n &&
           x->file.p[x->file.at + 1] == '\n';
}

/* Blanks, and a comment up to the end of its line. */
static void kam_skip_blanks(kam_lex_t *x) {
    while (kam_blank(kam_peek(x)) || kam_joined(x))
        x->file.at += kam_joined(x) ? 2 : 1;
    if (kam_peek(x) != '#')
        return;
    while (kam_peek(x) && kam_peek(x) != '\n')
        x->file.at++;
}

int kam_lex_command(kam_lex_t *x) {
    kam_skip_blanks(x);
    while (kam_peek(x) == '\n' || kam_peek(x) == ';') {
        x->file.at++;
        kam_skip_blanks(x);
    }
    return kam_peek(x) != 0;
}

/* ---------------- building a word ---------------- */

static void kam_word_start(kam_lex_t *x) {
    if (x->args == KAM_LEX_ARGS) {
        x->broken = 1;
        x->args--;
    }
    x->arg[x->args] = x->text + x->used;
}

static void kam_word_char(kam_lex_t *x, char c) {
    if (x->used + 1 < KAM_LEX_TEXT)
        x->text[x->used++] = c;
    else
        x->broken = 1;
}

/* An empty word counts only when it was in quotes. */
static void kam_word_end(kam_lex_t *x, int keep_empty) {
    if (!keep_empty && x->arg[x->args] == x->text + x->used)
        return;
    x->text[x->used] = 0;
    if (x->used + 1 < KAM_LEX_TEXT)
        x->used++;
    else
        x->broken = 1;
    x->args++;
}

/* The name behind a '$'. 0 = there is none, the '$' is text. */
static int kam_take_name(kam_lex_t *x, char *name) {
    int brace = kam_peek(x) == '{';
    kam_usize n = 0;
    if (brace)
        kam_take(x);
    while (kam_lex_name(kam_peek(x))) {
        char c = kam_take(x);
        if (n + 1 < KAM_LEX_NAME)
            name[n++] = c;
        else
            x->broken = 1;
    }
    name[n] = 0;
    if (brace && kam_take(x) != '}')
        x->broken = 1;
    return brace || n > 0;
}

static void kam_expand(kam_lex_t *x, int quoted) {
    char name[KAM_LEX_NAME];
    const char *v;
    if (!kam_take_name(x, name)) {
        /* $"text" is text that GRUB would translate. */
        if (quoted || kam_peek(x) != '"')
            kam_word_char(x, '$');
        return;
    }
    for (v = x->var(x->ctx, name); *v; v++) {
        if (quoted || !kam_blank(*v)) {
            kam_word_char(x, *v);
        } else {
            kam_word_end(x, 0);
            kam_word_start(x);
        }
    }
}

static void kam_single(kam_lex_t *x) {
    while (kam_peek(x) && kam_peek(x) != '\'')
        kam_word_char(x, kam_take(x));
    if (kam_take(x) != '\'')
        x->broken = 1;
}

/* In double quotes a backslash protects only these. */
static void kam_double_escape(kam_lex_t *x) {
    char c = kam_peek(x);
    if (c == '\n') {
        kam_take(x);
        return;
    }
    if (c != '"' && c != '\\' && c != '$')
        kam_word_char(x, '\\');
    else
        kam_word_char(x, kam_take(x));
}

static void kam_double(kam_lex_t *x) {
    while (kam_peek(x) && kam_peek(x) != '"') {
        char c = kam_take(x);
        if (c == '$')
            kam_expand(x, 1);
        else if (c == '\\')
            kam_double_escape(x);
        else
            kam_word_char(x, c);
    }
    if (kam_take(x) != '"')
        x->broken = 1;
}

/* One character outside of quotes, or what it starts. */
static void kam_word_part(kam_lex_t *x, char c) {
    switch (c) {
    case '\'':
        x->plain = 0;
        kam_single(x);
        break;
    case '"':
        x->plain = 0;
        kam_double(x);
        break;
    case '$':
        kam_expand(x, 0);
        break;
    case '\\':
        x->plain = 0;
        if (kam_peek(x))
            kam_word_char(x, kam_take(x));
        break;
    default:
        kam_word_char(x, c);
    }
}

int kam_lex_word(kam_lex_t *x) {
    kam_skip_blanks(x);
    if (kam_ends_command(kam_peek(x)))
        return 0;
    x->plain = 1;
    kam_word_start(x);
    while (!kam_blank(kam_peek(x)) && !kam_ends_command(kam_peek(x)) &&
           !kam_joined(x))
        kam_word_part(x, kam_take(x));
    kam_word_end(x, !x->plain);
    return 1;
}
