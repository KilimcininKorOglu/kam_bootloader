/* KAM: keys for the password prompts, see keys.h. */

#include "kam/keys.h"
#include "kam/menu.h"

#define KAM_KEYBOARDS_MAX 16u
#define KAM_POLL_US 20000u

#define KAM_SHIFT_VALID 0x80000000u
#define KAM_SHIFT_HELD 0x3u  /* right or left Shift */
#define KAM_ALTGR_HELD 0x10u /* right Alt */
#define KAM_TOGGLE_VALID 0x80u
#define KAM_CAPS_ON 0x4u

/* EFI_KEY_DATA */
typedef struct kam_key_data {
    kam_key_t key;
    kam_u32 shift;
    kam_u8 toggle;
} kam_key_data_t;

/* EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL */
typedef struct kam_text_in_ex {
    void *reset;
    kam_status_t (*read_key)(struct kam_text_in_ex *self, kam_key_data_t *key);
} kam_text_in_ex_t;

static const kam_guid_t KAM_GUID_TEXT_IN_EX = {
    0xdd9e7534, 0x7762, 0x4698,
    {0x8c, 0x14, 0xf5, 0x85, 0x17, 0xa6, 0x25, 0xaa}};

static kam_text_in_ex_t *kam_boards[KAM_KEYBOARDS_MAX];
static kam_usize kam_board_count;

/* The console of the firmware joins the keys of all devices, and then a
 * serial line looks like a keyboard. So each device is read on its own. */
static void kam_find_boards(kam_system_table_t *st) {
    kam_boot_services_t *bs = st->boot;
    kam_handle_t *handles = 0;
    kam_usize n = 0, i;
    kam_board_count = 0;
    if (KAM_EFI_ERROR(bs->locatehandlebuf(KAM_BY_PROTOCOL,
                                          &KAM_GUID_TEXT_IN_EX, 0, &n,
                                          &handles)))
        return;
    for (i = 0; i < n && kam_board_count < KAM_KEYBOARDS_MAX; i++) {
        kam_text_in_ex_t *in = 0;
        if (handles[i] != st->console_in &&
            !KAM_EFI_ERROR(bs->handle_proto(handles[i], &KAM_GUID_TEXT_IN_EX,
                                            (void **)&in)) &&
            in)
            kam_boards[kam_board_count++] = in;
    }
    bs->free_pool(handles);
}

static kam_u32 kam_key_value(const kam_key_t *key) {
    return key->scan == KAM_SCAN_ESC ? KAM_KEY_ESC : key->unicode;
}

/* A device that does not know the state of Shift is no keyboard. */
static void kam_press_of(const kam_key_data_t *d, kam_press_t *p) {
    p->key = kam_key_value(&d->key);
    p->plain = !(d->shift & KAM_SHIFT_VALID);
    if (d->shift & KAM_SHIFT_HELD)
        p->mods |= KAM_MOD_SHIFT;
    if (d->shift & KAM_ALTGR_HELD)
        p->mods |= KAM_MOD_ALTGR;
    if ((d->toggle & KAM_TOGGLE_VALID) && (d->toggle & KAM_CAPS_ON))
        p->mods |= KAM_MOD_CAPS;
}

static int kam_poll_boards(kam_press_t *p) {
    kam_usize i;
    for (i = 0; i < kam_board_count; i++) {
        kam_key_data_t d = {{0, 0}, 0, 0};
        if (KAM_EFI_ERROR(kam_boards[i]->read_key(kam_boards[i], &d)))
            continue;
        kam_press_of(&d, p);
        if (p->key)
            return 1;
        p->mods = 0; /* Shift or another key without a character */
    }
    return 0;
}

/* A keyboard that only the console knows. */
static int kam_poll_console(kam_system_table_t *st, kam_press_t *p) {
    kam_key_t key = {0, 0};
    if (KAM_EFI_ERROR(st->con_in->read_key(st->con_in, &key)))
        return 0;
    p->key = kam_key_value(&key);
    return p->key != 0;
}

/* The console would take a key away from its device and lose the state of
 * AltGr, so it is asked only when there is no device. A keyboard may come
 * later: each round looks for them again. */
void kam_keys_wait(kam_system_table_t *st, kam_press_t *p) {
    for (;;) {
        kam_find_boards(st);
        if (kam_board_count ? kam_poll_boards(p) : kam_poll_console(st, p))
            return;
        st->boot->stall(KAM_POLL_US);
    }
}
