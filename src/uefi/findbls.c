/* KAM: list the Linux entries (bls.h) of a volume through the firmware. */

#include "kam/scan.h"
#include "kam/fs.h"
#include "kam/pe.h"

#define KAM_BLS_PATH 1024u /* UTF-8 */

static kam_u64 kam_bls_info[KAM_INFO_BYTES / 8];
static kam_u8 kam_bls_buf[KAM_BLS_BYTES + 1];
static kam_u8 kam_bls_env[KAM_GRUBENV_BYTES];
static char kam_bls_name[KAM_INFO_NAME_MAX * 3];
static char kam_bls_path[KAM_BLS_PATH];

/* a + b + c. 0 = it does not fit. */
static int kam_join3(char *dst, const char *a, const char *b, const char *c) {
    const char *part[3];
    kam_usize n = 0, i, k;
    part[0] = a;
    part[1] = b;
    part[2] = c;
    for (k = 0; k < 3; k++) {
        for (i = 0; part[k][i]; i++) {
            if (n + 1 >= KAM_BLS_PATH)
                return 0;
            dst[n++] = part[k][i];
        }
    }
    dst[n] = 0;
    return 1;
}

/* Open base + path + name on the volume. 0 = it is not there. */
static kam_file_proto_t *kam_bls_open(kam_file_proto_t *root, const char *base,
                                      const char *path, const char *name) {
    kam_char16 wide[KAM_BLS_PATH];
    kam_file_proto_t *f = 0;
    kam_usize i;
    if (!kam_join3(kam_bls_path, base, path, name) ||
        !kam_utf16(wide, KAM_BLS_PATH, kam_bls_path))
        return 0;
    for (i = 0; wide[i]; i++) {
        if (wide[i] == '/')
            wide[i] = '\\';
    }
    return KAM_EFI_ERROR(root->open(root, &f, wide, KAM_EFI_FILE_MODE_READ, 0))
               ? 0
               : f;
}

/* At most cap bytes of the file, which is closed. Returns their number. */
static kam_usize kam_bls_read(kam_file_proto_t *f, kam_u8 *buf,
                              kam_usize cap) {
    kam_usize n = cap;
    if (!f)
        return 0;
    if (KAM_EFI_ERROR(f->read(f, &n, buf)))
        n = 0;
    f->close(f);
    return n;
}

static void kam_bls_file(kam_file_proto_t *root, const char *base,
                         const char *name, const kam_bls_src_t *src) {
    kam_usize n =
        kam_bls_read(kam_bls_open(root, base, KAM_BLS_DIR "/", name),
                     kam_bls_buf, sizeof(kam_bls_buf));
    if (n == 0 || n > KAM_BLS_BYTES)
        src->list->skipped++; /* unreadable or too long */
    else
        kam_bls_add(src, name, kam_bls_buf, n);
}

static int kam_uki_read(void *ctx, kam_u64 at, void *dst, kam_usize n) {
    kam_file_proto_t *f = (kam_file_proto_t *)ctx;
    kam_usize got = n;
    return KAM_EFI_ERROR(f->setpos(f, at)) ||
           KAM_EFI_ERROR(f->read(f, &got, dst)) || got != n;
}

/* The start of a section, at most cap bytes. */
static kam_usize kam_uki_section(const kam_pe_t *pe, const char *name,
                                 kam_u8 *buf, kam_usize cap) {
    kam_u64 at, n;
    if (!kam_pe_section(pe, name, &at, &n))
        return 0;
    if (n > cap)
        n = cap;
    return pe->read(pe->ctx, at, buf, n) ? 0 : n;
}

/* 1 = f holds a kernel. Without one it is an addon or an ordinary program. */
static int kam_uki_open(kam_file_proto_t *f, kam_pe_t *pe) {
    kam_file_info_t *info = (kam_file_info_t *)kam_bls_info;
    kam_usize size = sizeof(kam_bls_info);
    kam_u64 at, n;
    pe->read = kam_uki_read;
    pe->ctx = f;
    if (KAM_EFI_ERROR(f->getinfo(f, &KAM_GUID_FILE_INFO, &size, info)))
        return 0;
    pe->size = info->filesize;
    return kam_pe_open(pe) && kam_pe_section(pe, ".linux", &at, &n);
}

static void kam_uki_file(kam_file_proto_t *root, const char *base,
                         const char *name, const kam_bls_src_t *src) {
    static kam_u8 uname[256];
    kam_usize osrel_n, uname_n;
    kam_file_proto_t *f = kam_bls_open(root, base, KAM_UKI_DIR "/", name);
    kam_pe_t pe;
    if (!f)
        return;
    if (kam_uki_open(f, &pe)) {
        osrel_n =
            kam_uki_section(&pe, ".osrel", kam_bls_buf, KAM_OSREL_BYTES);
        uname_n = kam_uki_section(&pe, ".uname", uname, sizeof(uname));
        kam_uki_add(src, name, kam_bls_path, kam_bls_buf, osrel_n, uname,
                    uname_n);
    }
    f->close(f);
}

/* End the text at its first NUL. Line breaks become spaces, those at the
 * end go away. */
static void kam_uki_clean(char *line, kam_usize n) {
    kam_usize i;
    for (i = 0; i < n && line[i]; i++) {
        if ((kam_u8)line[i] < ' ')
            line[i] = ' ';
    }
    while (i > 0 && line[i - 1] == ' ')
        i--;
    line[i] = 0;
}

kam_uki_kind_t kam_uki_cmdline(kam_file_proto_t *root, const kam_char16 *path,
                               char *line, kam_usize cap) {
    kam_uki_kind_t kind = KAM_UKI_NONE;
    kam_file_proto_t *f = 0;
    kam_pe_t pe;
    kam_u64 at, n = 0;
    if (KAM_EFI_ERROR(root->open(root, &f, path, KAM_EFI_FILE_MODE_READ, 0)))
        return KAM_UKI_NONE;
    if (kam_uki_open(f, &pe)) {
        kind = KAM_UKI_OK;
        if (!kam_pe_section(&pe, ".cmdline", &at, &n))
            n = 0;
        if (n >= cap)
            kind = KAM_UKI_LONG;
        else
            kam_uki_clean(line, kam_uki_section(&pe, ".cmdline",
                                                (kam_u8 *)line, cap - 1));
    }
    f->close(f);
    return kind;
}

typedef void (*kam_bls_fn)(kam_file_proto_t *root, const char *base,
                           const char *name, const kam_bls_src_t *src);

/* Call fn for every file in base + path that ends with suffix. 0 = there is
 * no such directory. */
static int kam_bls_each(kam_file_proto_t *root, const char *base,
                        const char *path, const char *suffix,
                        const kam_bls_src_t *src, kam_bls_fn fn) {
    kam_file_proto_t *dir = kam_bls_open(root, base, path, "");
    const kam_u8 *info = (const kam_u8 *)kam_bls_info;
    kam_usize i;
    if (!dir)
        return 0;
    for (i = 0; i < KAM_BLS_FILES; i++) {
        kam_usize size = sizeof(kam_bls_info);
        if (KAM_EFI_ERROR(dir->read(dir, &size, kam_bls_info)) || size == 0)
            break;
        if (!(*(const kam_u64 *)(info + KAM_INFO_ATTR_OFF) & KAM_ATTR_DIR) &&
            kam_utf8(kam_bls_name, sizeof(kam_bls_name),
                     (const kam_char16 *)(info + KAM_INFO_NAME_OFF)) &&
            kam_bls_wants(kam_bls_name, suffix))
            fn(root, base, kam_bls_name, src);
    }
    src->list->skipped += i == KAM_BLS_FILES; /* perhaps more files */
    dir->close(dir);
    return 1;
}

void kam_bls_volume(kam_file_proto_t *root, const char *system,
                    kam_bls_src_t *src) {
    static char base[KAM_BLS_BASES][KAM_BLS_PATH];
    kam_u32 i;
    for (i = 0; i < KAM_BLS_BASES; i++) {
        if (!kam_join3(base[i], system, kam_bls_base(i), ""))
            return;
    }
    src->env = kam_bls_env;
    for (i = 0; i < KAM_BLS_BASES; i++) {
        src->env_size =
            kam_bls_read(kam_bls_open(root, base[i], KAM_GRUBENV, ""),
                         kam_bls_env, sizeof(kam_bls_env));
        if (kam_bls_each(root, base[i], KAM_BLS_DIR, ".conf", src,
                         kam_bls_file))
            break;
    }
    for (i = 0; i < KAM_BLS_BASES; i++) {
        if (kam_bls_each(root, base[i], KAM_UKI_DIR, ".efi", src,
                         kam_uki_file))
            break;
    }
}
