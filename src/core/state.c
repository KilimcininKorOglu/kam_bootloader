/* KAM: the entries that were started last, see state.h. */

#include "kam/state.h"
#include "kam/blk.h" /* kam_le32 */
#include "kam/menu.h"
#include "kam/sha256.h"

#define KAM_STATE_VERSION 1u
#define KAM_STATE_LAST 16u
#define KAM_STATE_BEFORE 32u
#define KAM_STATE_SUM 504u

static const kam_u8 kam_state_start[8] = {'K', 'A', 'M', 'S',
                                          'T', 'A', 'T', 'E'};

static void kam_copy(kam_u8 *dst, const kam_u8 *src, kam_usize n) {
    while (n-- > 0)
        dst[n] = src[n];
}

static int kam_same(const kam_u8 *a, const kam_u8 *b, kam_usize n) {
    while (n > 0 && a[n - 1] == b[n - 1])
        n--;
    return n == 0;
}

static int kam_none(const kam_u8 *id) {
    static const kam_u8 zero[KAM_ID_BYTES] = {0};
    return kam_same(id, zero, KAM_ID_BYTES);
}

int kam_state_magic(const kam_u8 *buf) {
    return kam_same(buf, kam_state_start, sizeof(kam_state_start));
}

void kam_state_read(kam_state_t *s, const kam_u8 *buf, kam_usize n) {
    kam_u8 sum[32];
    kam_usize i;
    s->usable = n == KAM_STATE_BYTES && kam_state_magic(buf);
    for (i = 0; i < KAM_ID_BYTES; i++) {
        s->last[i] = 0;
        s->before[i] = 0;
    }
    if (!s->usable || kam_le32(buf + 8) != KAM_STATE_VERSION)
        return;
    kam_sha256_once(buf, KAM_STATE_SUM, sum);
    if (!kam_same(buf + KAM_STATE_SUM, sum, KAM_STATE_BYTES - KAM_STATE_SUM))
        return;
    kam_copy(s->last, buf + KAM_STATE_LAST, KAM_ID_BYTES);
    kam_copy(s->before, buf + KAM_STATE_BEFORE, KAM_ID_BYTES);
}

void kam_state_write(const kam_state_t *s, kam_u8 *buf) {
    kam_u8 sum[32];
    kam_usize i;
    for (i = 0; i < KAM_STATE_BYTES; i++)
        buf[i] = 0;
    kam_copy(buf, kam_state_start, sizeof(kam_state_start));
    buf[8] = KAM_STATE_VERSION;
    kam_copy(buf + KAM_STATE_LAST, s->last, KAM_ID_BYTES);
    kam_copy(buf + KAM_STATE_BEFORE, s->before, KAM_ID_BYTES);
    kam_sha256_once(buf, KAM_STATE_SUM, sum);
    kam_copy(buf + KAM_STATE_SUM, sum, KAM_STATE_BYTES - KAM_STATE_SUM);
}

/* Entries of KAM.INI may share a kernel, so the label counts. That of a BLS
 * entry stays out: it changes when a second kernel comes, its file name does
 * not. */
void kam_state_id(kam_entry_t *e, const void *place, kam_usize n) {
    kam_u8 sum[32], kind = (kam_u8)e->kind;
    const char *name = e->name[0] ? e->name : e->label;
    kam_usize len = 0;
    kam_sha256_t c;
    while (name[len])
        len++;
    kam_sha256_init(&c);
    kam_sha256_update(&c, (const kam_u8 *)place, n);
    kam_sha256_update(&c, &kind, 1);
    kam_sha256_update(&c, (const kam_u8 *)e->path,
                      (kam_strlen16(e->path) + 1) * sizeof(kam_char16));
    kam_sha256_update(&c, (const kam_u8 *)name, len);
    kam_sha256_final(&c, sum);
    kam_copy(e->id, sum, KAM_ID_BYTES);
}

/* The first entry with this ID. */
static void kam_mark_one(kam_list_t *list, const kam_u8 *id,
                         kam_mark_t mark) {
    kam_usize i;
    for (i = 0; i < list->count && !kam_none(id); i++) {
        kam_entry_t *e = &list->entries[i];
        if (!e->recovery && kam_same(e->id, id, KAM_ID_BYTES)) {
            e->mark = mark;
            return;
        }
    }
}

void kam_state_mark(const kam_state_t *s, kam_list_t *list) {
    kam_mark_one(list, s->before, KAM_MARK_BEFORE);
    kam_mark_one(list, s->last, KAM_MARK_LAST);
}

kam_usize kam_state_default(const kam_config_t *cfg) {
    kam_usize i;
    for (i = 0; i < cfg->list.count && cfg->saved; i++) {
        if (cfg->list.entries[i].mark == KAM_MARK_LAST)
            return i;
    }
    return kam_menu_default(&cfg->list, cfg->def);
}

int kam_state_note(kam_state_t *s, const kam_entry_t *e) {
    if (!s->usable || e->recovery || kam_same(s->last, e->id, KAM_ID_BYTES))
        return 0;
    kam_copy(s->before, s->last, KAM_ID_BYTES);
    kam_copy(s->last, e->id, KAM_ID_BYTES);
    return 1;
}
