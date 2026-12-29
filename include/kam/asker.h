#ifndef KAM_ASKER_H
#define KAM_ASKER_H

/* What the prompts for a password or a passphrase need from each path. */

#include "types.h"
#include "keymap.h"
#include "luks.h" /* kam_mem_t */

typedef struct kam_asker {
    void *ctx;
    void (*print)(void *ctx, const char *text);
    void (*star)(void *ctx);                 /* a character was typed */
    void (*key)(void *ctx, kam_press_t *p);  /* waits */
    kam_keymap_t *map;
    const kam_mem_t *mem; /* for a passphrase */
} kam_asker_t;

/* The line above a prompt that names the keyboard layout. */
void kam_asker_layout(const kam_asker_t *a);

/* The next character or KAM_KEY_*. After Tab the layout is another one, and
 * the caller asks again. */
kam_u32 kam_asker_key(const kam_asker_t *a);

#endif
