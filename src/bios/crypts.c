/* KAM: encrypted partitions of the boot drive, see bios_crypts.h. */

#include "kam/bios_crypts.h"
#include "kam/bios_addrs.h"
#include "kam/menu.h" /* keys */
#include "kam/unlock.h"

static kam_luks_t kam_crypts[KAM_CRYPTS_MAX];
static kam_u32 kam_crypt_count;

void kam_crypts_see(kam_blk_t *b) {
    static kam_luks_t l;
    kam_u32 i;
    if (!kam_luks_probe(&l, b))
        return;
    for (i = 0; i < kam_crypt_count; i++) {
        if (kam_crypts[i].start != l.start)
            continue;
        if (kam_crypts[i].open)
            kam_luks_blk(b, &kam_crypts[i]);
        return;
    }
    if (kam_crypt_count < KAM_CRYPTS_MAX)
        kam_crypts[kam_crypt_count++] = l;
}

kam_luks_t *kam_crypts_get(kam_u32 number) {
    return number < kam_crypt_count ? &kam_crypts[number] : 0;
}

/* The BIOS keeps the last 16 keys in its data area, also those that were
 * read. The words at KAM_KEYS_HEAD say where the first and the next one are. */
#define KAM_KEYS_HEAD 0x41Au
#define KAM_KEYS_FIRST 0x41Eu
#define KAM_KEYS_BYTES 32u

static void kam_forget_keys(void) {
    volatile kam_u16 *head = (volatile kam_u16 *)KAM_KEYS_HEAD;
    volatile kam_u8 *keys = (volatile kam_u8 *)KAM_KEYS_FIRST;
    kam_u32 i;
    for (i = 0; i < KAM_KEYS_BYTES; i++)
        keys[i] = 0;
    head[1] = head[0];
}

void kam_crypts_wipe(void) {
    kam_u32 i;
    kam_forget_keys();
    for (i = 0; i < kam_crypt_count; i++)
        kam_luks_close(&kam_crypts[i]);
}

/* ---------------- passphrase ---------------- */

typedef struct kam_crypts_job {
    void (*print)(const char *text);
    kam_u32 (*key)(void);
    const kam_memmap_t *map;
    kam_u64 top;
} kam_crypts_job_t;

static void kam_job_print(void *ctx, const char *text) {
    ((const kam_crypts_job_t *)ctx)->print(text);
}

static void kam_job_star(void *ctx) {
    ((const kam_crypts_job_t *)ctx)->print("*");
}

/* The BIOS knows one byte for a character, and the bytes above ASCII mean
 * something else on each keyboard: they are left out. */
static kam_u32 kam_job_key(void *ctx) {
    kam_u32 key;
    do {
        key = ((const kam_crypts_job_t *)ctx)->key();
    } while (key == 0 || key > 0x7F);
    return key;
}

/* Only one piece is in use at a time, and nothing else lives there yet. */
static void *kam_job_get(void *ctx, kam_u64 bytes) {
    const kam_crypts_job_t *j = (const kam_crypts_job_t *)ctx;
    if (bytes >= j->top)
        return 0;
    return (void *)kam_memmap_top(j->map, bytes, KAM_KERNEL_MIN, j->top);
}

static void kam_job_put(void *ctx, void *at, kam_u64 bytes) {
    (void)ctx;
    (void)at;
    (void)bytes;
}

int kam_crypts_ask(kam_luks_t *l, void (*print)(const char *text),
                   kam_u32 (*key)(void), const kam_memmap_t *map,
                   kam_u64 top) {
    kam_crypts_job_t j;
    kam_mem_t mem;
    kam_asker_t a;
    j.print = print;
    j.key = key;
    j.map = map;
    j.top = top;
    mem.get = kam_job_get;
    mem.put = kam_job_put;
    mem.ctx = &j;
    a.ctx = &j;
    a.print = kam_job_print;
    a.star = kam_job_star;
    a.key = kam_job_key;
    a.mem = &mem;
    return kam_unlock_ask(l, &a);
}
