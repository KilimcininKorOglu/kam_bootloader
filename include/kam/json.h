#ifndef KAM_JSON_H
#define KAM_JSON_H

/* Reads JSON where it lies, for the header of LUKS2. It does not check the
 * grammar: a damaged text gives values that are missing or wrong, but no
 * read goes outside of the text and every loop ends. No allocation. */

#include "types.h"

/* A value: the characters from at up to end. */
typedef struct kam_json {
    const char *at;
    const char *end;
} kam_json_t;

/* The first value of a text with n characters. 0 = there is none. */
int kam_json_open(kam_json_t *v, const char *text, kam_usize n);

/* Walk through an object or an array. *pos starts at 0. name is empty in an
 * array. 0 = no more. */
int kam_json_next(const kam_json_t *v, kam_usize *pos, kam_json_t *name,
                  kam_json_t *item);

/* The member of an object with this name. 0 = there is none. */
int kam_json_get(const kam_json_t *v, const char *name, kam_json_t *item);

/* 1 = v is this string. */
int kam_json_is(const kam_json_t *v, const char *text);

/* Copy a string with its terminator. 0 = no string, or no room. */
int kam_json_text(const kam_json_t *v, char *out, kam_usize cap);

/* A whole number, also one in quotes: LUKS2 writes 64 bits that way. */
int kam_json_number(const kam_json_t *v, kam_u64 *out);

/* A string in Base64. 0 = it is none, or longer than cap bytes. */
int kam_json_bytes(const kam_json_t *v, kam_u8 *out, kam_usize cap,
                   kam_usize *len);

#endif
