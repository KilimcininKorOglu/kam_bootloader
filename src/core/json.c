/* KAM JSON reader. See json.h for what it does not check. */

#include "kam/json.h"

static int kam_json_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static const char *kam_json_skip(const char *p, const char *end) {
    while (p < end && kam_json_space(*p))
        p++;
    return p;
}

/* p is at the opening quote. Returns the place behind the closing one. */
static const char *kam_json_string(const char *p, const char *end) {
    for (p++; p < end && *p != '"'; p++) {
        if (*p == '\\' && p + 1 < end)
            p++;
    }
    return p < end ? p + 1 : end;
}

/* p is at the opening bracket. */
static const char *kam_json_group(const char *p, const char *end) {
    kam_usize depth = 0;
    while (p < end) {
        char c = *p;
        if (c == '"') {
            p = kam_json_string(p, end);
            continue;
        }
        p++;
        if (c == '{' || c == '[')
            depth++;
        if ((c == '}' || c == ']') && --depth == 0)
            break;
    }
    return p;
}

static int kam_json_stops(char c) {
    return kam_json_space(c) || c == ',' || c == ':' || c == '}' || c == ']';
}

/* The value at p. Returns the place behind it. */
static const char *kam_json_value(const char *p, const char *end,
                                  kam_json_t *v) {
    v->at = p;
    if (p < end && *p == '"') {
        p = kam_json_string(p, end);
    } else if (p < end && (*p == '{' || *p == '[')) {
        p = kam_json_group(p, end);
    } else {
        while (p < end && !kam_json_stops(*p))
            p++;
    }
    v->end = p;
    return p;
}

int kam_json_open(kam_json_t *v, const char *text, kam_usize n) {
    kam_json_value(kam_json_skip(text, text + n), text + n, v);
    return v->at < v->end;
}

/* The name in front of a member. 0 = there is none. */
static const char *kam_json_name(const char *p, const char *end,
                                 kam_json_t *name) {
    if (p == end || *p != '"')
        return 0;
    p = kam_json_skip(kam_json_value(p, end, name), end);
    if (p == end || *p != ':')
        return 0;
    return kam_json_skip(p + 1, end);
}

int kam_json_next(const kam_json_t *v, kam_usize *pos, kam_json_t *name,
                  kam_json_t *item) {
    const char *p = v->at + *pos;
    if (v->at == v->end || (*v->at != '{' && *v->at != '['))
        return 0;
    if (*pos == 0)
        p++;
    p = kam_json_skip(p, v->end);
    if (p < v->end && *p == ',')
        p = kam_json_skip(p + 1, v->end);
    name->at = name->end = p;
    if (*v->at == '{')
        p = kam_json_name(p, v->end, name);
    if (!p)
        return 0;
    p = kam_json_value(p, v->end, item);
    *pos = (kam_usize)(p - v->at);
    return item->at < item->end;
}

int kam_json_is(const kam_json_t *v, const char *text) {
    const char *p = v->at;
    if (p == v->end || *p++ != '"')
        return 0;
    while (*text && p < v->end && *p == *text) {
        p++;
        text++;
    }
    return *text == 0 && p + 1 == v->end && *p == '"';
}

int kam_json_get(const kam_json_t *v, const char *name, kam_json_t *item) {
    kam_usize pos = 0;
    kam_json_t found;
    while (kam_json_next(v, &pos, &found, item)) {
        if (kam_json_is(&found, name))
            return 1;
    }
    return 0;
}

/* One character of a string. Only the escapes that stand for themselves:
 * the values that count here are plain ASCII. 0 = the end, -1 = another
 * escape. */
static int kam_json_char(const kam_json_t *v, const char **p) {
    char c;
    if (*p + 1 >= v->end) /* the closing quote */
        return 0;
    c = *(*p)++;
    if (c != '\\')
        return (kam_u8)c;
    c = *(*p)++;
    return c == '/' || c == '"' || c == '\\' ? c : -1;
}

static int kam_json_is_string(const kam_json_t *v) {
    return v->end - v->at >= 2 && *v->at == '"' && v->end[-1] == '"';
}

int kam_json_text(const kam_json_t *v, char *out, kam_usize cap) {
    const char *p = v->at + 1;
    kam_usize n = 0;
    int c;
    if (!kam_json_is_string(v))
        return 0;
    while ((c = kam_json_char(v, &p)) > 0) {
        if (n + 1 >= cap)
            return 0;
        out[n++] = (char)c;
    }
    out[n] = 0;
    return c == 0;
}

int kam_json_number(const kam_json_t *v, kam_u64 *out) {
    const char *p = v->at, *end = v->end;
    kam_u64 n = 0;
    if (kam_json_is_string(v)) {
        p++;
        end--;
    }
    if (p == end)
        return 0;
    for (; p < end; p++) {
        kam_u64 digit = (kam_u64)(*p - '0');
        if (digit > 9 || n > (~(kam_u64)0 - digit) / 10)
            return 0;
        n = n * 10 + digit;
    }
    *out = n;
    return 1;
}

/* The six bits of a character, -1 = it has none. */
static int kam_base64(int c) {
    if (c >= 'A' && c <= 'Z')
        return c - 'A';
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 26;
    if (c >= '0' && c <= '9')
        return c - '0' + 52;
    if (c == '+')
        return 62;
    return c == '/' ? 63 : -1;
}

int kam_json_bytes(const kam_json_t *v, kam_u8 *out, kam_usize cap,
                   kam_usize *len) {
    const char *p = v->at + 1;
    kam_u32 bits = 0;
    kam_u32 have = 0;
    int c;
    *len = 0;
    if (!kam_json_is_string(v))
        return 0;
    while ((c = kam_json_char(v, &p)) > 0 && c != '=') {
        int six = kam_base64(c);
        if (six < 0)
            return 0;
        bits = (bits << 6 | (kam_u32)six) & 0xFFFFFFu;
        have += 6;
        if (have < 8)
            continue;
        have -= 8;
        if (*len == cap)
            return 0;
        out[(*len)++] = (kam_u8)(bits >> have);
    }
    return c >= 0;
}
