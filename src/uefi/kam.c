/* KAM UEFI application. x86_64 + AArch64 from a single source.
 * Freestanding C, no libc.
 *
 * Flow: banner -> INI config + multi-volume scan -> menu ->
 * ELF direct-boot, Linux EFI stub, ISO as RAM disk, or EFI chainload. */

#include "kam/efi.h"
#include "kam/console.h"
#include "kam/memmap.h"
#include "kam/elf.h"
#include "kam/raw_serial.h"
#include "kam/scan.h"
#include "kam/iso.h"
#include "kam/config.h"
#include "kam/edit.h"
#include "kam/gop.h"
#include "kam/linux.h"
#include "kam/menu.h"
#include "kam/password.h"
#include "kam/remember.h"
#include "kam/state.h"
#include "kam/bootlog.h"
#include "kam/acpi.h"
#include "kam/devpath.h"
#include "kam/ramdisk.h"
#include "kam/windows.h"
#include "kam/secure.h"
#include "kam/screen.h"
#include "kam/bzimage.h"
#include "kam/fsdriver.h"
#include "kam/unlock.h"

#if defined(__x86_64__)
#define KAM_ARCH_NAME "x86_64 UEFI"
#elif defined(__aarch64__)
#define KAM_ARCH_NAME "AArch64 UEFI"
#else
#define KAM_ARCH_NAME "unknown UEFI"
#endif

#define KAM_MAP_REQ_MAX (1u << 20) /* 1MB sanity cap on map bytes */
#define KAM_MAP_SPARE 8192u        /* map growth between read and exit */
#define KAM_FILE_MAX (1u << 30)    /* 1GB sanity cap on file size */

static kam_memmap_t kam_map;
/* EFI_FILE_INFO: 80 bytes + a name of up to 255 characters. */
static kam_u64 kam_info_buf[(80 + 256 * 2) / 8];
static kam_config_t kam_cfg;

/* What every boot path needs from efi_main. */
typedef struct kam_ctx {
    kam_handle_t image;
    kam_system_table_t *st;
    kam_boot_services_t *bs;
    kam_handle_t our_dev;
    const kam_u8 *our_path; /* device path of our own file, may be 0 */
    kam_file_proto_t *own_root; /* KAM.INI and BOOT.LOG live here */
    kam_file_proto_t *root;     /* our own volume, then the selected one */
} kam_ctx_t;

static const kam_char16 KAM_INI_PATH[] = {
    '\\', 'K', 'A', 'M', '\\', 'K', 'A', 'M', '.', 'I', 'N', 'I', 0};

/* ---------------- helpers ---------------- */

static void kam_log_char(char c) {
    char tmp[2] = {c, 0};
    kam_log(tmp);
}

static void kam_log_path(const kam_char16 *p) {
    for (; *p; p++)
        kam_log_char((char)(*p < 128 ? *p : '?'));
}

static void kam_free(kam_boot_services_t *bs, void *p) {
    if (p && bs->free_pool)
        bs->free_pool(p);
}

/* Halt with a reason. The keys of encrypted disks must not stay in memory
 * until somebody turns the computer off. */
static void kam_stop(const char *why) {
    kam_log(why);
    kam_fsdrv_wipe();
    kam_raw_halt();
}

/* ---------------- menu ---------------- */

static int kam_has_input(const kam_system_table_t *st) {
    return st->con_in && st->con_in->read_key && st->boot->stall;
}

/* The editor follows at once. The screen stays as it is until then: an empty
 * one in between would flicker. */
static int kam_edit_next(const kam_list_t *list, int edit) {
    return edit && (!kam_cfg.has_pw || list->inner);
}

/* Returns the chosen entry, or sel when nobody can choose. */
static kam_usize kam_menu(kam_system_table_t *st, const kam_list_t *list,
                          kam_usize timeout, kam_usize sel,
                          const char *notice, int *edit) {
    kam_screen_t scr;
    *edit = 0;
    if (timeout == 0 && sel != KAM_MENU_STAY) {
        kam_log("Booting default now.\n");
    } else if (!kam_screen_open(st, &scr)) {
        if (sel == KAM_MENU_STAY)
            kam_stop("KAM: no console for a passphrase, halting.\n");
        kam_log("KAM: no console for a menu, booting default.\n");
    } else {
        sel = kam_menu_run(&scr, list, timeout, sel, notice, edit);
        if (!kam_edit_next(list, *edit))
            kam_screen_close(&scr);
    }
    return sel;
}

/* ---------------- memory map ---------------- */

/* Firmware memory map. The buffer stays allocated until the kernel runs:
 * any allocation or free makes the map key stale. */
typedef struct kam_fw_map {
    kam_u8 *buf;
    kam_usize cap;
    kam_usize size;
    kam_usize desc_size;
    kam_usize key;
} kam_fw_map_t;

/* EFI_MEMORY_TYPE to the shared map. The code and data variants of loader
 * and boot services memory differ only in page protection, so they merge
 * into the data type. That also keeps EfiLoaderCode, whose raw value is 1,
 * from reading as free RAM. */
static kam_u32 kam_map_type(kam_u32 efi_type) {
    switch (efi_type) {
    case KAM_EFI_CONVENTIONAL:
        return KAM_MEM_FREE;
    case KAM_EFI_LOADER_CODE:
        return KAM_EFI_LOADER_DATA;
    case KAM_EFI_BOOT_CODE:
        return KAM_EFI_BOOT_DATA;
    default:
        return efi_type;
    }
}

/* Convert firmware descriptors into the shared kernel map. Returns 0 when
 * they do not fit: a kernel must never get a part of the map. */
static int kam_store_map(const kam_fw_map_t *m) {
    kam_usize off;
    kam_map.count = 0;
    kam_map._pad = 0;
    for (off = 0; off + m->desc_size <= m->size; off += m->desc_size) {
        const kam_mem_desc_t *d = (const kam_mem_desc_t *)(m->buf + off);
        if (!kam_memmap_add(&kam_map, d->phys, d->pages * 4096u,
                            kam_map_type(d->type),
                            (kam_u32)(d->attr & 0xFFFFFFFFu)))
            return 0;
    }
    return 1;
}

/* Read the current map into the existing buffer: no allocation, so this
 * is also legal after a failed ExitBootServices. */
static kam_status_t kam_read_map(kam_boot_services_t *bs, kam_fw_map_t *m) {
    kam_u32 desc_ver = 0;
    kam_status_t s;
    m->size = m->cap;
    s = bs->get_map(&m->size, (kam_mem_desc_t *)m->buf, &m->key,
                    &m->desc_size, &desc_ver);
    if (!KAM_EFI_ERROR(s) && m->desc_size < sizeof(kam_mem_desc_t))
        return KAM_EFI_DEVICE_ERROR;
    return s;
}

/* Allocate a map buffer with room for the descriptors that later
 * allocations add, then read the map. */
static kam_status_t kam_alloc_map(kam_boot_services_t *bs, kam_fw_map_t *m) {
    kam_status_t s;
    m->buf = 0;
    m->cap = 0;
    s = kam_read_map(bs, m);
    if (s != KAM_EFI_BUFFER_TOO_SMALL || m->size > KAM_MAP_REQ_MAX)
        return KAM_EFI_DEVICE_ERROR;
    m->cap = m->size + KAM_MAP_SPARE;
    s = bs->alloc_pool(KAM_EFI_LOADER_DATA, m->cap, (void **)&m->buf);
    if (KAM_EFI_ERROR(s))
        return s;
    return kam_read_map(bs, m);
}

/* ---------------- files ---------------- */

/* Read an open file into an AllocatePool buffer of its own size. */
static kam_status_t kam_read_all(kam_boot_services_t *bs, kam_file_proto_t *f,
                                 kam_u8 **img_out, kam_usize *size_out) {
    kam_file_info_t *info = (kam_file_info_t *)kam_info_buf;
    kam_usize info_size = sizeof(kam_info_buf);
    kam_usize size, got;
    kam_status_t s = f->getinfo(f, &KAM_GUID_FILE_INFO, &info_size, info);
    if (KAM_EFI_ERROR(s))
        return s;
    size = info->filesize;
    if (size > KAM_FILE_MAX)
        return KAM_EFI_UNSUPPORTED;
    /* One spare byte: an empty file is readable too. */
    s = bs->alloc_pool(KAM_EFI_LOADER_DATA, size + 1, (void **)img_out);
    if (KAM_EFI_ERROR(s))
        return s;
    got = size;
    s = f->read(f, &got, *img_out);
    if (!KAM_EFI_ERROR(s) && got == size) {
        *size_out = size;
        return KAM_EFI_SUCCESS;
    }
    kam_free(bs, *img_out);
    return KAM_EFI_ERROR(s) ? s : KAM_EFI_DEVICE_ERROR;
}

/* Read a whole file (CHAR16 path). KAM_EFI_NOT_FOUND = no such file. */
static kam_status_t kam_read_file(kam_ctx_t *c, const kam_char16 *path,
                                  kam_u8 **img_out, kam_usize *size_out) {
    kam_file_proto_t *f = 0;
    kam_status_t s = c->root->open(c->root, &f, path, KAM_EFI_FILE_MODE_READ,
                                   0);
    if (KAM_EFI_ERROR(s))
        return s;
    s = kam_read_all(c->bs, f, img_out, size_out);
    f->close(f);
    return s;
}

/* LoadImage gives these for a file that Secure Boot does not trust. */
static int kam_untrusted(kam_status_t s) {
    return s == KAM_EFI_ACCESS_DENIED || s == KAM_EFI_SECURITY_VIOLATION;
}

static const char *kam_status_text(kam_status_t s) {
    if (s == KAM_EFI_NOT_FOUND)
        return " missing";
    if (kam_untrusted(s))
        return " refused, not signed with a trusted key";
    return " unreadable";
}

static void kam_log_status(const char *what, kam_status_t s) {
    kam_log(what);
    kam_log(kam_status_text(s));
    kam_log(", status ");
    kam_log_hex(s);
    kam_log("\n");
}

/* ---------------- encrypted disks ---------------- */

static void kam_ask_print(void *ctx, const char *text) {
    (void)ctx;
    kam_log(text);
}

/* The log does not tell how long the passphrase is. */
static void kam_ask_star(void *ctx) {
    (void)ctx;
    kam_log_conout("*");
}

static kam_u32 kam_ask_key(void *ctx) {
    kam_system_table_t *st = (kam_system_table_t *)ctx;
    for (;;) {
        kam_key_t key;
        if (st->con_in->read_key(st->con_in, &key) != KAM_EFI_SUCCESS)
            st->boot->stall(50000);
        else
            return key.scan == KAM_SCAN_ESC ? KAM_KEY_ESC : key.unicode;
    }
}

static void *kam_mem_get(void *ctx, kam_u64 bytes) {
    void *p = 0;
    if (KAM_EFI_ERROR(((kam_boot_services_t *)ctx)
                          ->alloc_pool(KAM_EFI_LOADER_DATA, bytes, &p)))
        return 0;
    return p;
}

static void kam_mem_put(void *ctx, void *at, kam_u64 bytes) {
    (void)bytes;
    kam_free((kam_boot_services_t *)ctx, at);
}

/* 1 = the disk is open now. */
static int kam_unlock_disk(kam_ctx_t *c, kam_luks_t *l) {
    kam_mem_t mem = {kam_mem_get, kam_mem_put, c->bs};
    kam_asker_t a = {c->st, kam_ask_print, kam_ask_star, kam_ask_key, &mem};
    if (!kam_has_input(c->st)) {
        kam_log("KAM: no input for a passphrase\n");
        return 0;
    }
    if (!kam_fsdrv_guard(c->bs)) {
        kam_log("KAM: the key could not be wiped later, disk not opened\n");
        return 0;
    }
    return kam_unlock_ask(l, &a);
}

/* The files of a disk that was opened. */
static void kam_reread_disks(kam_ctx_t *c) {
    kam_fsdrv_remove(c->bs);
    kam_fsdrv_install(c->bs);
}

/* The disks that KAM.INI wants open before the menu. */
static void kam_unlock_first(kam_ctx_t *c) {
    kam_luks_t *l;
    kam_u32 i;
    int opened = 0;
    for (i = 0; (l = kam_fsdrv_crypt(i)) != 0; i++) {
        l->home = kam_unlock_wanted(&kam_cfg, l);
        if (l->home && !l->open)
            opened |= kam_unlock_disk(c, l);
    }
    if (opened)
        kam_reread_disks(c);
}

/* The disk of an entry. Returns the notice for the menu. */
static const char *kam_unlock_entry(kam_ctx_t *c, const kam_entry_t *e) {
    kam_luks_t *l;
    kam_u32 i;
    for (i = 0; (l = kam_fsdrv_crypt(i)) != 0; i++) {
        if (l->open || !kam_unlock_opens(e, l))
            continue;
        if (!kam_unlock_disk(c, l))
            break;
        kam_reread_disks(c);
        return "KAM: the encrypted disk is open";
    }
    return "KAM: the encrypted disk is not open";
}

static void kam_add_unlocks(void) {
    kam_luks_t *l;
    kam_u32 i;
    for (i = 0; (l = kam_fsdrv_crypt(i)) != 0; i++) {
        if (!l->open)
            kam_unlock_add(&kam_cfg.list, l);
    }
}

/* ---------------- password gate ---------------- */

/* Read one password line with '*' echo. Returns its length. */
static kam_usize kam_read_password(kam_system_table_t *st, char *pw) {
    kam_usize len = 0;
    for (;;) {
        kam_key_t key;
        if (st->con_in->read_key(st->con_in, &key) != KAM_EFI_SUCCESS) {
            st->boot->stall(50000);
            continue;
        }
        if (key.unicode == '\r')
            return len;
        if (kam_password_key_in(pw, &len, key.unicode))
            kam_log_conout("*");
    }
}

/* Boot password gate: 3 tries, then halt (returning would fall through
 * to the next firmware boot option). */
static void kam_password_gate(kam_system_table_t *st) {
    int tries;
    if (!kam_cfg.has_pw)
        return;
    if (!kam_has_input(st))
        kam_stop("KAM: no input for password, halting.\n");
    for (tries = 0; tries < KAM_PW_TRIES; tries++) {
        char pw[KAM_PW_CHARS];
        int ok;
        kam_log("Password: ");
        ok = kam_password_ok(&kam_cfg, pw, kam_read_password(st, pw));
        kam_wipe(pw, sizeof(pw));
        kam_log("\n");
        if (ok)
            return;
        kam_log("KAM: wrong password\n");
    }
    kam_stop("KAM: access denied\n");
}

/* ---------------- ELF ---------------- */

static void kam_print_map(void) {
    kam_u64 free_bytes = 0;
    kam_u32 i;
    for (i = 0; i < kam_map.count; i++) {
        kam_log("MEM ");
        kam_log_hex(kam_map.entries[i].base);
        kam_log(" len ");
        kam_log_hex(kam_map.entries[i].len);
        kam_log(" type ");
        kam_log_u64(kam_map.entries[i].type);
        kam_log("\n");
        if (kam_map.entries[i].type == 1)
            free_bytes += kam_map.entries[i].len;
    }
    kam_log("Free RAM: ");
    kam_log_u64(free_bytes);
    kam_log(" bytes\n");
}

/* Allocate the whole span once: segments may share pages. As loader code,
 * because firmware may map loader data as not executable, and the kernel
 * starts under the page tables of the firmware. */
static kam_status_t kam_claim_segments(kam_boot_services_t *bs,
                                       const kam_seg_t *segs,
                                       kam_usize nseg) {
    kam_u64 lo = ~(kam_u64)0, hi = 0, addr;
    kam_status_t s;
    kam_usize i;
    for (i = 0; i < nseg; i++) {
        kam_u64 b = segs[i].paddr & ~(kam_u64)4095u;
        kam_u64 e = (segs[i].paddr + segs[i].memsz + 4095u) & ~(kam_u64)4095u;
        if (b < lo)
            lo = b;
        if (e > hi)
            hi = e;
    }
    addr = lo;
    s = bs->alloc_pages(KAM_ALLOC_ADDRESS, KAM_EFI_LOADER_CODE,
                        (hi - lo) / 4096u, &addr);
    if (KAM_EFI_ERROR(s) || addr != lo) {
        kam_log("KAM: segment alloc failed\n");
        return KAM_EFI_DEVICE_ERROR;
    }
    return KAM_EFI_SUCCESS;
}

/* Read the kernel file and place its segments. */
static kam_status_t kam_load_elf(kam_ctx_t *c, const kam_char16 *path,
                                 kam_u64 *entry) {
    kam_seg_t segs[KAM_ELF_MAXSEG];
    kam_usize nseg = 0, ksize = 0;
    kam_u8 *kimg = 0;
    kam_status_t s = kam_read_file(c, path, &kimg, &ksize);
    if (KAM_EFI_ERROR(s)) {
        kam_log_status("KAM: kernel file", s);
        return s;
    }
    kam_log("KAM: kernel file bytes: ");
    kam_log_u64(ksize);
    kam_log("\n");
    *entry = kam_elf_prepare(kimg, ksize, segs, &nseg);
    if (*entry == 0) {
        kam_log("KAM: bad kernel ELF\n");
        return KAM_EFI_UNSUPPORTED;
    }
    s = kam_claim_segments(c->bs, segs, nseg);
    if (KAM_EFI_ERROR(s))
        return s;
    kam_elf_commit(kimg, segs, nseg);
    while (nseg > 0) {
        nseg--;
        kam_cpu_sync_code(segs[nseg].paddr, segs[nseg].memsz);
    }
    return KAM_EFI_SUCCESS;
}

/* The last console lines, then the art over them. The text console shares
 * the framebuffer, so after this only direct serial is used. */
static void kam_draw_header(kam_boot_services_t *bs) {
    kam_canvas_t canvas;
    int gop = kam_gop_setup(bs, &canvas);
    if (gop) {
        kam_log("GOP ");
        kam_log_u64(canvas.info->w);
        kam_log("x");
        kam_log_u64(canvas.info->h);
        kam_log("\n");
    }
    kam_log("KAM: exiting boot services.\n");
    kam_log_no_conout();
    if (gop)
        kam_gop_paint(&canvas);
}

/* ExitBootServices needs the key of the current map, so GetMemoryMap is
 * the last call before it. A timer event may still change the map in
 * between: read it again and retry. After the first failed attempt the
 * firmware allows nothing but these two calls. */
static kam_status_t kam_exit_boot(kam_ctx_t *c, kam_fw_map_t *m) {
    kam_status_t s = KAM_EFI_DEVICE_ERROR;
    int tries;
    for (tries = 0; tries < 3 && KAM_EFI_ERROR(s); tries++) {
        s = kam_read_map(c->bs, m);
        if (KAM_EFI_ERROR(s))
            return s;
        s = c->bs->exit_bs(c->image, m->key);
    }
    return s;
}

/* Serial port for the lines after ExitBootServices. x86_64 has COM1 at a
 * fixed address. AArch64 machines have none, so without an ACPI entry the
 * loader stays silent: a write to a wrong address can hang the machine. */
static void kam_find_serial(const kam_system_table_t *st) {
#if defined(__aarch64__)
    kam_u64 base = 0;
    kam_usize i;
    for (i = 0; i < st->config_count && base == 0; i++) {
        if (kam_guid_eq(&st->config[i].guid, &KAM_GUID_ACPI20))
            base = kam_acpi_pl011((const kam_u8 *)st->config[i].table);
    }
    kam_pl011 = (volatile kam_u32 *)base;
#else
    (void)st;
#endif
}

/* ELF direct-boot: map, load, ExitBootServices, jump. Never returns once
 * boot services are gone. */
static kam_status_t kam_boot_elf(kam_ctx_t *c, const kam_char16 *path) {
    kam_fw_map_t m;
    kam_u64 entry = 0;
    kam_status_t s;
    if (kam_secure_boot(c->st)) { /* an ELF file carries no signature */
        kam_log("KAM: Secure Boot is on, an ELF kernel cannot be verified\n");
        return KAM_EFI_UNSUPPORTED;
    }
    s = kam_alloc_map(c->bs, &m);
    if (KAM_EFI_ERROR(s)) {
        kam_log("KAM: GetMemoryMap failed\n");
        return s;
    }
    if (!kam_store_map(&m)) {
        kam_log("KAM: memory map has too many ranges\n");
        return KAM_EFI_UNSUPPORTED;
    }
    kam_print_map();
    s = kam_load_elf(c, path, &entry);
    if (KAM_EFI_ERROR(s))
        return s;
    kam_find_serial(c->st);
    kam_draw_header(c->bs);
    kam_log_flush(c->own_root);
    s = kam_exit_boot(c, &m);

    /* Firmware console is dead from here on. Direct serial only. */
    kam_raw_serial_init();
    if (KAM_EFI_ERROR(s) || !kam_store_map(&m)) {
        kam_raw_puts("KAM: ExitBootServices or its map failed, halting.\n");
        kam_fsdrv_wipe(); /* the firmware may not have told us */
        kam_raw_halt();
    }
    kam_raw_puts("KAM: jumping to kernel.\n");
    ((kam_kernel_fn)entry)(&kam_map);
    kam_raw_puts("KAM: kernel returned, halting.\n");
    kam_raw_halt();
    return KAM_EFI_SUCCESS;
}

/* ---------------- chainload ---------------- */

static void kam_devpath_node(kam_u8 *n, kam_u8 type, kam_u8 sub,
                             kam_usize len) {
    n[0] = type;
    n[1] = sub;
    n[2] = (kam_u8)(len & 0xFF);
    n[3] = (kam_u8)((len >> 8) & 0xFF);
}

/* Volume device path + FILEPATH node + end node, in a pool buffer. */
static kam_u8 *kam_file_devpath(kam_boot_services_t *bs, kam_handle_t dev,
                                const kam_char16 *path) {
    const kam_u8 *base = 0;
    kam_u8 *buf = 0;
    kam_usize prefix, chars, node_len, i;

    if (KAM_EFI_ERROR(
            bs->handle_proto(dev, &KAM_GUID_DEVPATH, (void **)&base)) ||
        !base)
        return 0;
    prefix = kam_devpath_len(base);
    chars = kam_strlen16(path) + 1;
    node_len = 4 + chars * 2;
    if (prefix == 0 ||
        KAM_EFI_ERROR(bs->alloc_pool(KAM_EFI_LOADER_DATA,
                                     prefix + node_len + 4, (void **)&buf)))
        return 0;
    for (i = 0; i < prefix; i++)
        buf[i] = base[i];
    kam_devpath_node(buf + prefix, 4, 4, node_len);
    for (i = 0; i < chars; i++) {
        buf[prefix + 4 + i * 2] = (kam_u8)(path[i] & 0xFF);
        buf[prefix + 5 + i * 2] = (kam_u8)((path[i] >> 8) & 0xFF);
    }
    kam_devpath_node(buf + prefix + node_len, 0x7F, 0xFF, 4);
    return buf;
}

/* EFI chainload: LoadImage/StartImage of a file on the volume dev. A
 * program without options gets none, not an empty text: a UKI then takes
 * the command line that it brings. */
static kam_status_t kam_chainload(kam_ctx_t *c, kam_handle_t dev,
                                  const kam_char16 *file,
                                  const char *options) {
    kam_handle_t child = 0;
    kam_status_t s = KAM_EFI_NOT_FOUND;
    kam_u8 *path;

    kam_log("KAM: chainloading ");
    kam_log_path(file);
    kam_log("\n");
    kam_log_flush(c->own_root);
    path = kam_file_devpath(c->bs, dev, file);
    if (path) {
        s = kam_load_image(c->bs, c->image, path, &child);
        if (KAM_EFI_ERROR(s))
            kam_log_status("KAM: LoadImage", s);
        else if (options[0] &&
                 KAM_EFI_ERROR(s = kam_set_cmdline(c->bs, child, options)))
            c->bs->unload_image(child);
        if (!KAM_EFI_ERROR(s) && child)
            s = c->bs->start_image(child, 0, 0);
        kam_free(c->bs, path);
    }
    kam_log("KAM: chainload returned\n");
    kam_log_flush(c->own_root);
    return s;
}

/* ---------------- ISO ---------------- */

/* Default loader of a removable medium (UEFI 3.5.1.1). */
static const kam_char16 KAM_P_LOADER[] = {
    '\\', 'E', 'F', 'I', '\\', 'B', 'O', 'O', 'T', '\\', 'B', 'O', 'O', 'T',
#if defined(__aarch64__)
    'A', 'A', '6', '4',
#else
    'X', '6', '4',
#endif
    '.', 'E', 'F', 'I', 0};

static int kam_iso_read_sector(void *ctx, kam_u32 lba, kam_u8 *out) {
    kam_file_proto_t *f = (kam_file_proto_t *)ctx;
    kam_usize size = KAM_ISO_SECTOR;
    if (KAM_EFI_ERROR(f->setpos(f, (kam_u64)lba * KAM_ISO_SECTOR)) ||
        KAM_EFI_ERROR(f->read(f, &size, out)))
        return 1;
    return size != KAM_ISO_SECTOR;
}

/* Verify volume + catalog sector by sector before the long copy. */
static int kam_iso_ok(kam_file_proto_t *f) {
    kam_iso_io_t io;
    io.read = kam_iso_read_sector;
    io.ctx = f;
    io.puts = kam_log;
    io.putc = kam_log_char;
    io.putu = kam_log_u64;
    return kam_iso_boot_report(&io) == 0;
}

static const char *kam_ramdisk_error(kam_status_t s) {
    if (s == KAM_EFI_UNSUPPORTED)
        return "KAM: this firmware has no RAM disk support\n";
    if (s == KAM_EFI_OUT_OF_RESOURCES)
        return "KAM: not enough free RAM for this ISO\n";
    return "KAM: the ISO could not be read into RAM\n";
}

/* Copy the ISO into RAM, show it to the firmware as a CD and start the
 * loader on it. Only returns when that loader gives up. */
static kam_status_t kam_start_iso(kam_ctx_t *c, kam_file_proto_t *f) {
    kam_file_info_t *info = (kam_file_info_t *)kam_info_buf;
    kam_usize info_size = sizeof(kam_info_buf);
    kam_ramdisk_t rd;
    kam_handle_t dev;
    kam_status_t s = f->getinfo(f, &KAM_GUID_FILE_INFO, &info_size, info);

    if (KAM_EFI_ERROR(s))
        return s;
    kam_log("KAM: loading ");
    kam_log_u64((info->filesize + (1u << 20) - 1) >> 20);
    kam_log(" MB into RAM, this can take a while\n");
    s = kam_ramdisk_create(c->bs, f, info->filesize, &rd);
    if (KAM_EFI_ERROR(s)) {
        kam_log(kam_ramdisk_error(s));
        return s;
    }
    dev = kam_ramdisk_volume(c->bs, &rd, KAM_P_LOADER);
    if (dev) {
        s = kam_chainload(c, dev, KAM_P_LOADER, "");
    } else {
        kam_log("KAM: no UEFI loader for this machine in the ISO\n");
        s = KAM_EFI_NOT_FOUND;
    }
    kam_ramdisk_destroy(c->bs, &rd);
    return s;
}

/* Start the disc of Windows that d shows as a drive. */
static kam_status_t kam_start_windows(kam_ctx_t *c, const kam_win_drive_t *d) {
    kam_handle_t dev;
    if (!d->cd) {
        kam_log(d->why);
        kam_log("\n");
        return KAM_EFI_UNSUPPORTED;
    }
    dev = kam_cdrom_volume(d->cd, KAM_P_LOADER);
    if (!dev) {
        kam_log("KAM: no UEFI loader for this machine in the ISO\n");
        return KAM_EFI_NOT_FOUND;
    }
    kam_log("KAM: starting Windows from the ISO file\n");
    return kam_chainload(c, dev, KAM_P_LOADER, "");
}

static const char *kam_iso_why; /* 0, or why the ISO has no menu */

/* Windows starts from the file, all others from a copy in RAM. */
static kam_status_t kam_start_disc(kam_ctx_t *c, const kam_entry_t *e,
                                   kam_file_proto_t *f) {
    static kam_win_drive_t d;
    kam_win_kind_t kind = kam_win_drive_open(c->bs, e->dev, e->path, f, &d);
    kam_status_t s = KAM_EFI_SUCCESS;
    if (kind != KAM_WIN_NONE)
        s = kam_start_windows(c, &d);
    kam_win_drive_close(&d);
    if (kind != KAM_WIN_NONE)
        return s;
    if (kam_iso_why) {
        kam_log(kam_iso_why);
        kam_log("\n");
    }
    return kam_start_iso(c, f);
}

static kam_status_t kam_boot_iso(kam_ctx_t *c, const kam_entry_t *e) {
    kam_file_proto_t *f = 0;
    kam_status_t s;

    kam_log("KAM: probing ");
    kam_log_path(e->path);
    kam_log("\n");
    s = c->root->open(c->root, &f, e->path, KAM_EFI_FILE_MODE_READ, 0);
    if (KAM_EFI_ERROR(s) || !f) {
        kam_log("KAM: iso file missing\n");
        return KAM_EFI_NOT_FOUND;
    }
    if (kam_iso_ok(f)) {
        s = kam_start_disc(c, e, f);
    } else {
        kam_log("KAM: bad ISO image\n");
        s = KAM_EFI_UNSUPPORTED;
    }
    f->close(f);
    kam_log("KAM: iso boot returned\n");
    kam_log_flush(c->own_root);
    return s;
}

/* ---------------- Linux ---------------- */

/* The kernel is a PE image, so the firmware loads and relocates it. */
static kam_status_t kam_load_linux(kam_ctx_t *c, const kam_entry_t *e,
                                   kam_handle_t *kernel) {
    kam_u8 *path = kam_file_devpath(c->bs, e->dev, e->path);
    kam_status_t s;
    if (!path)
        return KAM_EFI_NOT_FOUND;
    s = kam_load_image(c->bs, c->image, path, kernel);
    kam_free(c->bs, path);
    return s;
}

/* The kernel cuts a longer command line, and the lost end may be the part
 * that matters. A file that cannot be read fails in LoadImage. */
static int kam_cmdline_fits(kam_ctx_t *c, const kam_entry_t *e) {
    static kam_u8 head[KAM_BZ_HEAD];
    kam_file_proto_t *f = 0;
    kam_usize got = sizeof(head), n = 0;
    kam_status_t s = c->root->open(c->root, &f, e->path,
                                   KAM_EFI_FILE_MODE_READ, 0);
    if (KAM_EFI_ERROR(s))
        return 1;
    s = f->read(f, &got, head);
    f->close(f);
    while (e->cmdline[n])
        n++;
    return KAM_EFI_ERROR(s) || got != sizeof(head) ||
           n <= kam_bz_cmdline_max(head);
}

static void kam_close_initrds(kam_initrds_t *ird) {
    while (ird->count > 0) {
        kam_file_proto_t *f = ird->file[--ird->count];
        f->close(f);
    }
}

static kam_status_t kam_open_initrds(kam_ctx_t *c, const kam_char16 *path,
                                     kam_initrds_t *ird) {
    ird->count = 0;
    for (; path[0]; path = kam_path_next(path)) {
        kam_status_t s = KAM_EFI_UNSUPPORTED;
        if (ird->count < KAM_INITRD_MAX)
            s = c->root->open(c->root, &ird->file[ird->count], path,
                              KAM_EFI_FILE_MODE_READ, 0);
        if (KAM_EFI_ERROR(s)) {
            kam_close_initrds(ird);
            return s;
        }
        ird->count++;
    }
    return KAM_EFI_SUCCESS;
}

static kam_status_t kam_boot_linux(kam_ctx_t *c, const kam_entry_t *e) {
    kam_initrds_t initrd;
    kam_handle_t kernel = 0;
    kam_status_t s;

    kam_log("KAM: starting Linux ");
    kam_log_path(e->path);
    kam_log("\n");
    if (!kam_cmdline_fits(c, e)) {
        kam_log("KAM: the command line is too long for this kernel\n");
        return KAM_EFI_UNSUPPORTED;
    }
    s = kam_open_initrds(c, e->initrd, &initrd);
    if (KAM_EFI_ERROR(s)) {
        kam_log_status("KAM: initrd file", s);
        return s;
    }
    s = kam_load_linux(c, e, &kernel);
    if (KAM_EFI_ERROR(s)) {
        kam_log_status("KAM: Linux kernel", s);
    } else {
        kam_log_flush(c->own_root);
        s = kam_linux_start(c->bs, kernel, e->cmdline, &initrd);
        kam_log("KAM: Linux returned, status ");
        kam_log_hex(s);
        kam_log("\n");
    }
    kam_close_initrds(&initrd);
    kam_log_flush(c->own_root);
    return s;
}

/* ---------------- Windows layout probe ---------------- */

/* Existence checks for the well-known markers. bootmgfw.efi itself is
 * chainloaded through the normal .EFI path; WinPE remount + driver
 * injection happen inside Windows, out of scope. */
static int kam_try_open(kam_file_proto_t *root, const kam_char16 *path) {
    kam_file_proto_t *f = 0;
    if (KAM_EFI_ERROR(root->open(root, &f, path, KAM_EFI_FILE_MODE_READ, 0)))
        return 0;
    f->close(f);
    return 1;
}

static const kam_char16 KAM_P_MGFW[] = {
    '\\', 'E', 'F', 'I', '\\', 'M', 'i', 'c', 'r', 'o', 's', 'o', 'f', 't',
    '\\', 'B', 'o', 'o', 't', '\\', 'b', 'o', 'o', 't', 'm', 'g', 'f', 'w',
    '.', 'e', 'f', 'i', 0};
static const kam_char16 KAM_P_BCD[] = {
    '\\', 'E', 'F', 'I', '\\', 'M', 'i', 'c', 'r', 'o', 's', 'o', 'f', 't',
    '\\', 'B', 'o', 'o', 't', '\\', 'B', 'C', 'D', 0};
static const kam_char16 KAM_P_WIM[] = {
    '\\', 's', 'o', 'u', 'r', 'c', 'e', 's', '\\', 'i', 'n', 's', 't', 'a',
    'l', 'l', '.', 'w', 'i', 'm', 0};
static const kam_char16 KAM_P_ESD[] = {
    '\\', 's', 'o', 'u', 'r', 'c', 'e', 's', '\\', 'i', 'n', 's', 't', 'a',
    'l', 'l', '.', 'e', 's', 'd', 0};

static void kam_win_probe(kam_file_proto_t *root) {
    int mgfw = kam_try_open(root, KAM_P_MGFW);
    int bcd = kam_try_open(root, KAM_P_BCD);
    int wim = kam_try_open(root, KAM_P_WIM);
    int esd = kam_try_open(root, KAM_P_ESD);
    if (!(mgfw | bcd | wim | esd))
        return;
    kam_log("WIN markers mgfw=");
    kam_log_u64((kam_u64)mgfw);
    kam_log(" bcd=");
    kam_log_u64((kam_u64)bcd);
    kam_log(" wim=");
    kam_log_u64((kam_u64)wim);
    kam_log(" esd=");
    kam_log_u64((kam_u64)esd);
    kam_log("\n");
}

/* ---------------- entry list ---------------- */

static void kam_halt(const char *why) {
    kam_log(why);
    kam_log("KAM: halted, fix KAM.INI from another system.\n");
    kam_raw_halt();
}

/* Static config first: KAM/KAM.INI. Missing file = dynamic only. A file
 * that exists but cannot be used may hold a password, so the boot stops
 * instead of going on without it. */
static void kam_load_config(kam_ctx_t *c) {
    kam_u8 *buf = 0;
    kam_usize size = 0;
    kam_status_t s = kam_read_file(c, KAM_INI_PATH, &buf, &size);
    kam_config_parse(0, 0, &kam_cfg);
    if (s == KAM_EFI_NOT_FOUND)
        return;
    if (KAM_EFI_ERROR(s)) {
        kam_log_status("KAM: KAM.INI", s);
        kam_halt("KAM: config unusable\n");
    }
    if (size > KAM_CONFIG_MAX)
        kam_halt("KAM: KAM.INI is larger than 32768 bytes\n");
    kam_config_parse(buf, size, &kam_cfg);
    if (kam_cfg.pw_error)
        kam_halt("KAM: password setting is broken\n");
    kam_log("KAM: config entries: ");
    kam_log_u64(kam_cfg.list.count);
    kam_log(", values ignored: ");
    kam_log_u64(kam_cfg.list.skipped);
    kam_log("\n");
}

/* A logo that cannot be used is no reason to stop: the menu works without
 * it. */
static const kam_bmp_t *kam_load_logo(kam_ctx_t *c) {
    static kam_bmp_t logo;
    kam_u8 *file = 0;
    kam_usize size = 0;
    kam_status_t s;
    if (!kam_cfg.theme.logo)
        return 0;
    s = kam_read_file(c, kam_cfg.theme.logo, &file, &size);
    if (!KAM_EFI_ERROR(s) && kam_bmp_open(&logo, file, size))
        return &logo;
    kam_log("KAM: the logo is no BMP picture with 24 or 32 bits\n");
    if (!KAM_EFI_ERROR(s))
        kam_free(c->bs, file);
    return 0;
}

static void kam_load_theme(kam_ctx_t *c) {
    if (!kam_cfg.theme.used)
        return;
    kam_theme_finish(&kam_cfg.theme);
    kam_screen_theme(c->st, &kam_cfg.theme, kam_load_logo(c));
}

/* The device of a config entry. An entry whose volume is missing stays in
 * the menu: starting it tells why it cannot start. */
static void kam_place_entry(kam_ctx_t *c, kam_entry_t *e) {
    e->dev = c->our_dev;
    if (e->volume[0] == 0)
        return;
    e->dev = kam_fsdrv_find(c->bs, e->volume);
    if (!e->dev) {
        kam_log("KAM: no volume ");
        kam_log(e->volume);
        kam_log("\n");
    }
}

/* Append the files on every volume that the config does not list. */
static void kam_merge_scan(kam_ctx_t *c) {
    kam_usize i;
    for (i = 0; i < kam_cfg.list.count; i++)
        kam_place_entry(c, &kam_cfg.list.entries[i]);
    kam_scan_all(c->bs, c->our_dev, c->our_path, &kam_cfg.list);
}

static kam_status_t kam_boot_entry(kam_ctx_t *c, const kam_entry_t *e) {
    if (e->dev != c->our_dev) {
        c->root = 0;
        if (KAM_EFI_ERROR(kam_fs_open_volume(c->bs, e->dev, &c->root)) ||
            !c->root) {
            kam_log("KAM: volume unavailable\n");
            return KAM_EFI_NOT_FOUND;
        }
    }
    /* An entry without its file starts nothing. */
    if (kam_try_open(c->root, e->path))
        kam_remember_start(c->own_root, e);
    switch (e->kind) {
    case KAM_ENTRY_ELF:
        return kam_boot_elf(c, e->path);
    case KAM_ENTRY_LINUX:
        return kam_boot_linux(c, e);
    case KAM_ENTRY_ISO:
        return kam_boot_iso(c, e);
    default:
        return kam_chainload(c, e->dev, e->path, e->cmdline);
    }
}

/* ---------------- edit a command line ---------------- */

/* A kernel in one file brings its command line: put that into line. Returns
 * the reason when it cannot be changed, or 0. */
static const char *kam_uki_line(kam_ctx_t *c, const kam_entry_t *e,
                                char *line) {
    static char own[KAM_CMDLINE_CHARS];
    kam_file_proto_t *root = 0;
    kam_uki_kind_t kind;
    kam_usize i;
    if (!e->dev || KAM_EFI_ERROR(kam_fs_open_volume(c->bs, e->dev, &root)) ||
        !root)
        return "KAM: volume unavailable";
    kind = kam_uki_cmdline(root, e->path, own, sizeof(own));
    root->close(root);
    if (kind == KAM_UKI_NONE)
        return 0;
    if (kam_secure_boot(c->st)) /* the kernel would ignore the change */
        return "KAM: Secure Boot: this command line cannot be changed";
    if (kind == KAM_UKI_LONG)
        return "KAM: the command line is too long to edit";
    if (line[0]) /* the entry replaces it already */
        return 0;
    for (i = 0; own[i]; i++)
        line[i] = own[i];
    return 0;
}

/* Put the command line of e into line, KAM_CMDLINE_CHARS bytes. Returns the
 * reason when it cannot be changed, or 0. */
static const char *kam_entry_line(kam_ctx_t *c, const kam_entry_t *e,
                                  char *line) {
    kam_usize i;
    for (i = 0; i < KAM_CMDLINE_CHARS; i++)
        line[i] = 0;
    for (i = 0; e->cmdline[i]; i++)
        line[i] = e->cmdline[i];
    return e->kind == KAM_ENTRY_EFI ? kam_uki_line(c, e, line) : 0;
}

/* Change the command line of e, a copy of the entry in the menu. Returns 0
 * when it can start now, or the notice for the menu. */
static const char *kam_edit_entry(kam_ctx_t *c, kam_entry_t *e) {
    static char line[KAM_CMDLINE_CHARS];
    const char *why = kam_entry_line(c, e, line);
    kam_screen_t scr;
    int start;
    if (why)
        return why;
    if (!kam_screen_open(c->st, &scr))
        return "";
    start = kam_edit_run(&scr, e->label, line, sizeof(line));
    if (start) /* else the menu comes back */
        kam_screen_close(&scr);
    e->cmdline = line;
    return start ? 0 : "";
}

/* Make e ready to start. Returns 0, or the notice for the menu. */
static const char *kam_prepare_entry(kam_ctx_t *c, kam_entry_t *e, int edit) {
    static char own[KAM_CMDLINE_CHARS], line[KAM_CMDLINE_CHARS];
    if (e->recovery) {
        const char *why = kam_entry_line(c, e, own);
        if (why)
            return why;
        if (!kam_recovery_line(line, sizeof(line), own, kam_cfg.recovery))
            return "KAM: the command line is too long";
        e->cmdline = line;
    }
    return edit ? kam_edit_entry(c, e) : 0;
}

/* ---------------- menu of an ISO ---------------- */

static kam_list_t kam_iso_list;
static kam_entry_t kam_iso_whole; /* the ISO of the chosen entry */
static int kam_iso_chosen;

/* The ISO of an entry as an open file. */
static kam_file_proto_t *kam_iso_file(kam_ctx_t *c, const kam_entry_t *e) {
    kam_file_proto_t *root = 0, *f = 0;
    if (!e->dev || KAM_EFI_ERROR(kam_fs_open_volume(c->bs, e->dev, &root)) ||
        !root)
        return 0;
    if (KAM_EFI_ERROR(root->open(root, &f, e->path, KAM_EFI_FILE_MODE_READ,
                                 0)))
        f = 0;
    root->close(root);
    return f;
}

/* Read the entries of the ISO e. Returns the one for the countdown, or
 * KAM_MENU_STAY when the ISO has to go into RAM. */
static kam_usize kam_iso_open(kam_ctx_t *c, const kam_entry_t *e) {
    static kam_iso_host_t host;
    kam_file_proto_t *f = kam_iso_file(c, e);
    kam_usize def = KAM_MENU_STAY, i;
    const char *why;
    kam_handle_t dev = 0;
    kam_fs_t *fs;
    kam_iso_why = 0;
    if (!f) /* the start tells what is wrong */
        return KAM_MENU_STAY;
    why = kam_fsdrv_place(c->bs, e->dev, e->path, &host);
    fs = kam_fsdrv_iso(c->bs, e->dev, f, &dev);
    if (fs && !why) {
        def = kam_iso_entries(fs, &host, "efi", &kam_iso_list);
        why = KAM_ISO_NO_MENU;
    }
    for (i = 0; i < kam_iso_list.count; i++)
        kam_iso_list.entries[i].dev = dev;
    if (def == KAM_MENU_STAY) {
        kam_fsdrv_iso_close(c->bs);
        kam_iso_why = why ? why : KAM_ISO_NO_MENU;
    }
    return def;
}

/* Let the user choose from the entries of the ISO e. The countdown of the
 * main menu counts here too, so an ISO can start without a user. Returns 0
 * when e can start: it is the chosen entry then, or still the ISO when that
 * has no menu. Else the notice for the main menu. */
static const char *kam_iso_menu(kam_ctx_t *c, kam_entry_t *e) {
    kam_usize def = kam_iso_open(c, e), timeout = kam_cfg.timeout, sel, i;
    const char *notice = "";
    kam_entry_t pick;
    int edit;
    if (def == KAM_MENU_STAY)
        return 0;
    do {
        sel = kam_menu(c->st, &kam_iso_list, timeout, def, notice, &edit);
        if (sel == KAM_MENU_BACK) {
            kam_fsdrv_iso_close(c->bs);
            return "";
        }
        pick = kam_iso_list.entries[sel];
        timeout = KAM_MENU_FOREVER;
        notice = edit ? kam_edit_entry(c, &pick) : 0;
    } while (notice);
    for (i = 0; i < KAM_ID_BYTES; i++)
        pick.id[i] = e->id[i]; /* STATE remembers the ISO */
    kam_iso_whole = *e;
    kam_iso_chosen = 1;
    *e = pick;
    return 0;
}

/* Start e. With Secure Boot, the shim of this computer may not know the
 * maker of a kernel on an ISO. The ISO has a loader that the firmware
 * trusts and that knows the kernel: start this one from RAM. */
static kam_status_t kam_start_entry(kam_ctx_t *c, const kam_entry_t *e) {
    kam_status_t s = kam_boot_entry(c, e);
    if (!kam_iso_chosen || !kam_untrusted(s))
        return s;
    kam_log("KAM: trying the loader of the ISO\n");
    c->root->close(c->root);
    c->root = c->own_root;
    kam_fsdrv_iso_close(c->bs);
    return kam_boot_entry(c, &kam_iso_whole);
}

/* The entries of all disks behind those of KAM.INI. */
static void kam_build_list(kam_ctx_t *c, kam_list_place_t config) {
    kam_list_back(&kam_cfg.list, config);
    kam_merge_scan(c);
    kam_add_unlocks();
    kam_recovery_add(&kam_cfg.list, !kam_secure_boot(c->st));
    kam_remember_load(c->bs, c->own_root, &kam_cfg.list);
}

/* Let the user choose. The password counts for one start: the way back to
 * the menu locks it again. */
static void kam_choose(kam_ctx_t *c, kam_list_place_t config,
                       kam_entry_t *e) {
    kam_usize timeout = kam_cfg.timeout;
    const char *notice = "";
    int edit;
    for (;;) {
        *e = kam_cfg.list.entries[kam_menu(c->st, &kam_cfg.list, timeout,
                                           kam_state_default(&kam_cfg),
                                           notice, &edit)];
        timeout = KAM_MENU_FOREVER;
        if (e->kind == KAM_ENTRY_UNLOCK) {
            notice = kam_unlock_entry(c, e);
            kam_build_list(c, config);
            continue;
        }
        kam_password_gate(c->st);
        notice = kam_prepare_entry(c, e, edit);
        if (!notice && e->kind == KAM_ENTRY_ISO)
            notice = kam_iso_menu(c, e);
        if (!notice) {
            kam_log("KAM: selected ");
            kam_log(e->label);
            kam_log("\n");
            return;
        }
    }
}

/* Our own volume and its device handle. */
static kam_status_t kam_open_self(kam_ctx_t *c) {
    kam_loaded_image_t *li = 0;
    kam_status_t s = c->bs->handle_proto(c->image, &KAM_GUID_LOADED_IMAGE,
                                         (void **)&li);
    if (KAM_EFI_ERROR(s) || !li)
        return KAM_EFI_NOT_FOUND;
    c->our_dev = li->dev_handle;
    c->our_path = (const kam_u8 *)li->filepath;
    s = kam_fs_open_volume(c->bs, c->our_dev, &c->own_root);
    c->root = c->own_root;
    return KAM_EFI_ERROR(s) || !c->root ? KAM_EFI_NOT_FOUND : KAM_EFI_SUCCESS;
}

static kam_status_t kam_run(kam_ctx_t *c) {
    kam_list_place_t config;
    kam_entry_t e;
    kam_win_probe(c->root);
    kam_load_config(c);
    kam_load_theme(c);
    config = kam_list_here(&kam_cfg.list);
    kam_fsdrv_install(c->bs);
    kam_unlock_first(c);
    kam_build_list(c, config);
    if (kam_menu_empty(&kam_cfg.list)) {
        kam_log("KAM: nothing bootable found\n");
        return KAM_EFI_NOT_FOUND;
    }
    kam_choose(c, config, &e);
    return kam_start_entry(c, &e);
}

/* UEFI entry point: the linker script makes this symbol the entry. */
kam_status_t efi_main(kam_handle_t image, kam_system_table_t *st) {
    kam_ctx_t c;
    kam_status_t s;

    if (!st || !st->con_out || !st->boot)
        return KAM_EFI_UNSUPPORTED;
    c.image = image;
    c.st = st;
    c.bs = st->boot;
    c.our_dev = 0;
    c.our_path = 0;
    c.root = 0;
    c.own_root = 0;
    kam_log_init(st);
    /* The firmware resets the machine five minutes after it starts a
     * loader. A password prompt may wait longer. */
    if (c.bs->set_watchdog)
        c.bs->set_watchdog(0, 0, 0, 0);

    /* No screen clear: ClearScreen is optional on some firmware. */
    kam_log("KAM " KAM_ARCH_NAME "\n");
    if (KAM_EFI_ERROR(kam_open_self(&c))) {
        kam_log("KAM: no volume\n");
        return KAM_EFI_NOT_FOUND;
    }
    s = kam_run(&c);
    kam_fsdrv_remove(c.bs);
    kam_fsdrv_unguard(c.bs);
    return s;
}
