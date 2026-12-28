#ifndef KAM_TEXT_H
#define KAM_TEXT_H

/* Pieces of a text file: a pointer and a length, no copy, no allocation. */

#include "types.h"

typedef struct kam_text {
    const kam_u8 *p;
    kam_usize n;
} kam_text_t;

static inline int kam_is_space(kam_u8 c) {
    return c == ' ' || c == '\t';
}

static inline int kam_is_digit(kam_u8 c) {
    return c >= '0' && c <= '9';
}

static inline kam_u8 kam_lower(kam_u8 c) {
    return (kam_u8)(c >= 'A' && c <= 'Z' ? c + 32 : c);
}

/* t starts with the lower-case word w, letter case ignored. */
static inline int kam_starts(kam_text_t t, const char *w) {
    kam_usize i;
    for (i = 0; w[i]; i++) {
        if (i >= t.n || kam_lower(t.p[i]) != (kam_u8)w[i])
            return 0;
    }
    return 1;
}

static inline int kam_word_eq(kam_text_t t, const char *w) {
    kam_usize n = 0;
    while (w[n])
        n++;
    return t.n == n && kam_starts(t, w);
}

static inline kam_text_t kam_trim(kam_text_t t) {
    while (t.n > 0 && kam_is_space(t.p[0])) {
        t.p++;
        t.n--;
    }
    while (t.n > 0 && kam_is_space(t.p[t.n - 1]))
        t.n--;
    return t;
}

/* Cut the first word off t and return it. */
static inline kam_text_t kam_take_word(kam_text_t *t) {
    kam_text_t w = *t;
    w.n = 0;
    while (w.n < t->n && !kam_is_space(t->p[w.n]))
        w.n++;
    t->p += w.n;
    t->n -= w.n;
    *t = kam_trim(*t);
    return w;
}

/* Cut the first line off rest and return it without its end. A line ends
 * with LF or CR, so CR LF gives an empty line in between. */
static inline kam_text_t kam_take_line(kam_text_t *rest) {
    kam_text_t line = {rest->p, 0};
    while (line.n < rest->n && line.p[line.n] != '\n' && line.p[line.n] != '\r')
        line.n++;
    rest->p += line.n;
    rest->n -= line.n;
    if (rest->n > 0) { /* skip the line end itself */
        rest->p++;
        rest->n--;
    }
    return kam_trim(line);
}

/* A NUL byte means UTF-16 or binary data. */
static inline int kam_has_nul(kam_text_t t) {
    kam_usize i;
    for (i = 0; i < t.n; i++) {
        if (t.p[i] == 0)
            return 1;
    }
    return 0;
}

#endif
