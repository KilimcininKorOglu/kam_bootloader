/* KAM version order.
 * https://uapi-group.org/specifications/specs/version_format_specification/ */

#include "kam/bls.h"
#include "kam/text.h"

static int kam_is_alpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static int kam_in_version(char c) {
    return kam_is_alpha(c) || kam_is_digit((kam_u8)c) || c == '-' ||
           c == '.' || c == '~' || c == '^';
}

static const char *kam_skip_other(const char *s) {
    while (*s && !kam_in_version(*s))
        s++;
    return s;
}

/* Only one of them continues with mark: that one is lower. Both: go past
 * it. */
static int kam_cmp_mark(const char **a, const char **b, char mark) {
    if (**a != mark && **b != mark)
        return 0;
    if (**a != mark)
        return 1;
    if (**b != mark)
        return -1;
    (*a)++;
    (*b)++;
    return 0;
}

static kam_usize kam_digits(const char **s) {
    kam_usize n = 0;
    while (**s == '0')
        (*s)++;
    while (kam_is_digit((kam_u8)(*s)[n]))
        n++;
    return n;
}

/* Numbers of any length. No number is 0. */
static int kam_cmp_number(const char **a, const char **b) {
    kam_usize na = kam_digits(a), nb = kam_digits(b), i;
    if (na != nb)
        return na < nb ? -1 : 1;
    for (i = 0; i < na; i++) {
        if ((*a)[i] != (*b)[i])
            return (*a)[i] < (*b)[i] ? -1 : 1;
    }
    *a += na;
    *b += nb;
    return 0;
}

static int kam_cmp_letters(const char **a, const char **b) {
    while (kam_is_alpha(**a) && kam_is_alpha(**b)) {
        if (**a != **b)
            return **a < **b ? -1 : 1;
        (*a)++;
        (*b)++;
    }
    return kam_is_alpha(**a) - kam_is_alpha(**b);
}

static int kam_cmp_marks(const char **a, const char **b) {
    static const char marks[] = "-^.";
    kam_usize i;
    int r = 0;
    for (i = 0; marks[i] && r == 0; i++)
        r = kam_cmp_mark(a, b, marks[i]);
    return r;
}

int kam_version_cmp(const char *a, const char *b) {
    int r;
    for (;;) {
        a = kam_skip_other(a);
        b = kam_skip_other(b);
        r = kam_cmp_mark(&a, &b, '~');
        if (r)
            return r;
        if (!*a || !*b)
            return (*a != 0) - (*b != 0);
        r = kam_cmp_marks(&a, &b);
        if (r)
            return r;
        if (kam_is_digit((kam_u8)*a) || kam_is_digit((kam_u8)*b))
            r = kam_cmp_number(&a, &b);
        else
            r = kam_cmp_letters(&a, &b);
        if (r)
            return r;
    }
}
