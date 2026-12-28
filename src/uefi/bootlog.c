/* KAM boot log. Linear buffer (stops when full), ConOut mirror,
 * file flush through FileProtocol. */

#include "kam/bootlog.h"
#include "kam/efi.h"
#include "kam/console.h"

static kam_u8 kam_log_buf[KAM_LOG_SIZE];
static kam_usize kam_log_len;
static kam_system_table_t *kam_log_st;
static int kam_log_con;

void kam_log_init(struct kam_system_table *st) {
    kam_log_st = st;
    kam_log_con = 1;
}

void kam_log_no_conout(void) {
    kam_log_con = 0;
}

/* Console only: bypasses the persisted buffer. For keystroke echo and
 * other output that must never land in BOOT.LOG. */
void kam_log_conout(const char *s) {
    if (kam_log_con && kam_log_st && kam_log_st->con_out &&
        kam_log_st->con_out->output_string)
        kam_puts(kam_log_st, s);
}

static const kam_char16 KAM_LOG_PATH[] = {
    '\\', 'K', 'A', 'M', '\\', 'B', 'O', 'O', 'T', '.', 'L', 'O', 'G', 0};

#define KAM_EFI_FILE_MODE_RW (1u | 2u)
#define KAM_EFI_FILE_MODE_RW_CREATE \
    (KAM_EFI_FILE_MODE_RW | ((kam_u64)1u << 63))

void kam_log(const char *s) {
    const char *p = s;
    while (*p) {
        if (kam_log_len + 1 < KAM_LOG_SIZE)
            kam_log_buf[kam_log_len++] = (kam_u8)*p;
        p++;
    }
    if (kam_log_con && kam_log_st && kam_log_st->con_out &&
        kam_log_st->con_out->output_string)
        kam_puts(kam_log_st, s);
}

void kam_log_u64(kam_u64 v) {
    char buf[20];
    int i = 0;
    if (v == 0) {
        kam_log("0");
        return;
    }
    while (v > 0 && i < 20) {
        buf[i++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (i > 0) {
        char tmp[2] = {buf[--i], 0};
        kam_log(tmp);
    }
}

void kam_log_hex(kam_u64 v) {
    kam_usize i;
    kam_log("0x");
    for (i = 0; i < 16; i++) {
        kam_u8 n = (kam_u8)((v >> 60) & 0xF);
        char tmp[2] = {(char)(n < 10 ? '0' + n : 'a' + (n - 10)), 0};
        kam_log(tmp);
        v <<= 4;
    }
}

/* Write the whole buffer to a fresh file. Close flushes it. */
static kam_status_t kam_log_write(kam_file_proto_t *root) {
    kam_file_proto_t *f = 0;
    kam_usize size = kam_log_len;
    kam_status_t s, closed;

    /* Delete any previous log so a shorter boot leaves no tail. The
     * handle needs write access; Delete closes it in every case. */
    if (!KAM_EFI_ERROR(root->open(root, &f, KAM_LOG_PATH,
                                  KAM_EFI_FILE_MODE_RW, 0)))
        f->del(f);
    s = root->open(root, &f, KAM_LOG_PATH, KAM_EFI_FILE_MODE_RW_CREATE, 0);
    if (KAM_EFI_ERROR(s))
        return s;
    s = f->write(f, &size, kam_log_buf);
    closed = f->close(f);
    return KAM_EFI_ERROR(s) ? s : closed;
}

void kam_log_flush(struct kam_file_proto *root) {
    kam_status_t s = kam_log_write(root);
    if (KAM_EFI_ERROR(s)) /* read-only media, for example a CD */
        kam_log_conout("KAM: BOOT.LOG not written\n");
}
