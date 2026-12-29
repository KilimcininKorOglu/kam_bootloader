/* KAM main program for BIOS. Runs in 64-bit long mode at the top of the
 * free RAM, where load.c puts it. Freestanding.
 *
 * Flow: find the boot volume -> KAM.INI -> menu -> password -> kernel.
 * [kernel] and [linux] entries can start here, the others need UEFI. */

#include "kam/types.h"
#include "kam/memmap.h"
#include "kam/bios_addrs.h"
#include "kam/bios_call.h"
#include "kam/bios_console.h"
#include "kam/bios_core.h"
#include "kam/bios_crypts.h"
#include "kam/bios_bls.h"
#include "kam/bios_linux.h"
#include "kam/bios_remember.h"
#include "kam/btrfs.h"
#include "kam/config.h"
#include "kam/edit.h"
#include "kam/elf.h"
#include "kam/fs.h"
#include "kam/isolive.h"
#include "kam/udf.h"
#include "kam/menu.h"
#include "kam/lvm.h"
#include "kam/part.h"
#include "kam/password.h"
#include "kam/state.h"
#include "kam/unlock.h"

#define KAM_CD_SECTOR 4u /* in 512-byte sectors */
#define KAM_EFI_PLATFORM 0xEFu

static kam_disk_t kam_disk;
static kam_config_t kam_cfg;
static kam_keymap_t kam_keyboard;
static kam_u8 kam_sector[KAM_CD_SECTOR * KAM_SECTOR];
static kam_u8 kam_ini[KAM_CONFIG_MAX];
static kam_u64 kam_top; /* free RAM for kernels ends here: this program */

/* linker/bios_core.ld. Hidden: their addresses come from the place of the
 * code, without a relocation. */
#define KAM_HIDDEN __attribute__((visibility("hidden")))
typedef struct kam_rela {
    kam_u64 offset;
    kam_u64 info;
    kam_u64 addend;
} kam_rela_t;

#define KAM_RELA_RELATIVE 8u /* R_X86_64_RELATIVE */

extern KAM_HIDDEN kam_u8 kam_core_base[], kam_bss_start[], kam_bss_end[];
extern KAM_HIDDEN const kam_rela_t kam_rela_start[], kam_rela_end[];

/* The directory with KAM.INI. The second one is that of a Linux system
 * without a partition for /boot. */
#define KAM_HOMES 2
static const char *const kam_dir_paths[KAM_HOMES] = {"/KAM", "/boot/KAM"};
static const char *const kam_ini_paths[KAM_HOMES] = {"/KAM/KAM.INI",
                                                     "/boot/KAM/KAM.INI"};
static const char *const kam_state_paths[KAM_HOMES] = {"/KAM/STATE",
                                                       "/boot/KAM/STATE"};
#define KAM_KERNEL_FILE "/KAM/KERNEL.ELF"

static void kam_halt(const char *why) {
    kam_puts(why);
    kam_crypts_wipe();
    for (;;)
        kam_cpu_halt();
}

static const kam_memmap_t *kam_map(void) {
    return (const kam_memmap_t *)KAM_E820_BASE;
}

static void kam_print_e820(const kam_memmap_t *map) {
    kam_u64 free_bytes = 0;
    kam_u32 i;
    for (i = 0; i < map->count; i++) {
        if (map->entries[i].type == KAM_MEM_FREE)
            free_bytes += map->entries[i].len;
    }
    kam_puts("E820 entries: ");
    kam_put_u64(map->count);
    kam_puts("\nFree RAM: ");
    kam_put_u64(free_bytes);
    kam_puts(" bytes\n");
}

/* ---------------- volume ---------------- */

/* A volume of the boot drive, with the disk below it. */
typedef struct kam_vol {
    kam_blk_t blk;
    kam_fs_t fs;
    kam_lv_t lv;
    kam_u32 number; /* on the drive, from 1 on */
} kam_vol_t;

static kam_blk_t kam_whole;  /* the drive, for its partition table */
static kam_vol_t kam_own;    /* KAM.INI is here */
static kam_vol_t kam_picked; /* the volume an entry names */
static kam_pvs_t kam_pvs;    /* partitions with logical volumes */

/* Where KAM.INI is: below this directory, in one of the homes. */
static char kam_system[KAM_PATH_CHARS];
static int kam_home;

static int kam_mount(kam_vol_t *v, kam_u64 start, kam_u64 sectors) {
    kam_blk_init(&v->blk, kam_disk_read, &kam_disk, start, sectors);
    kam_crypts_see(&v->blk);
    return kam_fs_mount(&v->fs, &v->blk) == KAM_FS_OK;
}

/* All volumes of the drive: the partitions, then the logical volumes. */
typedef struct kam_vols {
    kam_parts_t parts;
    int in_parts;
    kam_u32 number;
    kam_u32 pv, lv;
} kam_vols_t;

static int kam_vols_open(kam_vols_t *w) {
    w->in_parts = 1;
    w->number = 0;
    w->pv = w->lv = 0;
    return kam_disk.ratio == 1 && kam_parts_open(&w->parts, &kam_whole);
}

static int kam_next_lv(kam_vols_t *w, kam_vol_t *v) {
    while (w->pv < kam_pvs.count) {
        kam_lv_status_t s =
            kam_lv_get(&kam_pvs, w->pv, w->lv++, &v->blk, &v->lv);
        if (s == KAM_LV_END) {
            w->pv++;
            w->lv = 0;
            continue;
        }
        v->number = ++w->number;
        if (s != KAM_LV_OK)
            continue;
        kam_lv_blk(&v->blk, &v->lv);
        if (kam_fs_mount(&v->fs, &v->blk) == KAM_FS_OK)
            return 1;
    }
    return 0;
}

/* The next volume that KAM can read. 0 = no more. */
static int kam_vols_next(kam_vols_t *w, kam_vol_t *v) {
    kam_part_t p;
    while (w->in_parts) {
        w->in_parts = kam_parts_next(&w->parts, &p);
        if (!w->in_parts)
            break;
        v->number = ++w->number;
        if (kam_mount(v, p.start, p.count))
            return 1;
    }
    return kam_next_lv(w, v);
}

/* A part of logical volumes, or of btrfs on several partitions. */
static void kam_add_part(kam_blk_t *b) {
    if (!kam_pv_add(&kam_pvs, b))
        kam_btrfs_add(b);
}

/* What has to be known before the first volume is mounted: the parts of
 * logical volumes, and those of btrfs on several partitions. */
static void kam_find_parts(void) {
    kam_parts_t parts;
    kam_part_t p;
    if (kam_disk.ratio != 1 || !kam_parts_open(&parts, &kam_whole))
        return;
    while (kam_parts_next(&parts, &p)) {
        kam_blk_init(&kam_picked.blk, kam_disk_read, &kam_disk, p.start,
                     p.count);
        kam_crypts_see(&kam_picked.blk);
        kam_add_part(&kam_picked.blk);
    }
}

/* A directory that cannot be read counts too: its KAM.INI may hold a
 * password, and another volume must not take its place. */
static int kam_has_config(void) {
    kam_u64 pos = 0;
    kam_fs_status_t s;
    kam_node_t n;
    int i;
    while ((s = kam_fs_system(&kam_own.fs, &pos, kam_system,
                              sizeof(kam_system))) == KAM_FS_OK) {
        for (i = 0; i < KAM_HOMES; i++) {
            if (kam_bios_find(&kam_own.fs, kam_system, kam_dir_paths[i], &n) !=
                KAM_FS_MISSING)
                return 1;
        }
    }
    return s != KAM_FS_MISSING;
}

/* The first KAM.INI, also one that cannot be read. */
static kam_fs_status_t kam_find_ini(kam_node_t *f) {
    kam_u64 pos = 0;
    kam_fs_status_t s;
    int i;
    while ((s = kam_fs_system(&kam_own.fs, &pos, kam_system,
                              sizeof(kam_system))) == KAM_FS_OK) {
        for (i = 0; i < KAM_HOMES; i++) {
            s = kam_bios_find(&kam_own.fs, kam_system, kam_ini_paths[i], f);
            kam_home = i;
            if (s != KAM_FS_MISSING)
                return s;
        }
    }
    kam_system[0] = 0;
    kam_home = 0;
    return s;
}

/* The volume with this UUID or label. */
static int kam_mount_named(kam_vol_t *v, const char *name) {
    kam_vols_t w;
    if (!kam_vols_open(&w))
        return 0;
    while (kam_vols_next(&w, v)) {
        if (kam_fs_is(&v->fs, name))
            return 1;
    }
    return 0;
}

/* The first volume with a directory of KAM, else the first one that KAM can
 * read. */
static int kam_mount_disk(void) {
    kam_vols_t w;
    int any;
    for (any = 0; any < 2; any++) {
        if (!kam_vols_open(&w))
            return 0;
        while (kam_vols_next(&w, &kam_own)) {
            if (any || kam_has_config())
                return 1;
        }
    }
    return 0;
}

static int kam_read_cd(kam_u32 lba) {
    return kam_disk_read(&kam_disk, (kam_u64)lba * KAM_CD_SECTOR,
                         KAM_CD_SECTOR, kam_sector) == 0;
}

/* The UEFI boot image of the CD: a FAT volume that El Torito lists after a
 * section header (0x90, or 0x91 for the last one) for platform 0xEF. */
static int kam_mount_cd(void) {
    kam_usize at;
    if (!kam_read_cd(17) || !kam_read_cd(kam_le32(kam_sector + 71)))
        return 0;
    for (at = 64; at + 64 <= sizeof(kam_sector); at += 32) {
        const kam_u8 *h = kam_sector + at;
        kam_u64 lba = (kam_u64)kam_le32(h + 32 + 8) * KAM_CD_SECTOR;
        if ((h[0] | 1) == 0x91 && h[1] == KAM_EFI_PLATFORM)
            return lba != 0 && lba < kam_disk.sectors &&
                   kam_mount(&kam_own, lba, kam_disk.sectors - lba);
    }
    return 0;
}

static const kam_asker_t *kam_asker(void);

/* 1 = the disk is open, and what is inside is known. */
static int kam_unlock_disk(kam_luks_t *l) {
    if (!kam_crypts_ask(l, kam_asker(), kam_map(), kam_top))
        return 0;
    kam_luks_blk(&kam_picked.blk, l);
    kam_add_part(&kam_picked.blk);
    return 1;
}

/* Find the volume with KAM.INI. name = "": the first one that fits. */
static int kam_mount_own(const char *name) {
    if (name[0])
        return kam_mount_named(&kam_own, name);
    return kam_disk.ratio == 1 ? kam_mount_disk() : kam_mount_cd();
}

/* KAM.INI may be on an encrypted disk: open one after the other until it is
 * there. */
static int kam_mount_locked(const char *name) {
    kam_luks_t *l;
    kam_u32 i;
    for (i = 0; (l = kam_crypts_get(i)) != 0; i++) {
        if (kam_unlock_disk(l) && kam_mount_own(name))
            return 1;
    }
    return 0;
}

/* An installed KAM names its volume. No other one can take its place, or a
 * second KAM.INI would get around the password. */
static void kam_open_volume(const kam_handoff_t *hand) {
    if (kam_disk_open(&kam_disk, hand->call, hand->drive))
        kam_halt("KAM: the BIOS cannot read the boot drive, halting\n");
    kam_blk_init(&kam_whole, kam_disk_read, &kam_disk, 0, kam_disk.sectors);
    kam_find_parts();
    if (kam_mount_own(hand->config_volume) ||
        kam_mount_locked(hand->config_volume))
        return;
    kam_halt(hand->config_volume[0]
                 ? "KAM: the volume with KAM.INI is missing, halting\n"
                 : "KAM: no readable volume on the boot drive, halting\n");
}

/* The volume of an entry, 0 = it is not on the boot drive. */
static kam_fs_t *kam_entry_volume(const kam_entry_t *e) {
    if (e->volume[0] == 0 || kam_fs_is(&kam_own.fs, e->volume))
        return &kam_own.fs;
    return kam_mount_named(&kam_picked, e->volume) ? &kam_picked.fs : 0;
}

/* ---------------- entries ---------------- */

/* The same rule as on UEFI: a file that exists but cannot be used may hold
 * a password, so the boot stops instead of going on without it. */
static void kam_load_config(void) {
    kam_node_t f;
    kam_fs_status_t s = kam_find_ini(&f);
    kam_config_parse(0, 0, &kam_cfg);
    if (s == KAM_FS_MISSING)
        return;
    if (s == KAM_FS_OK && f.size > KAM_CONFIG_MAX)
        kam_halt("KAM: KAM.INI is larger than 32768 bytes, halting\n");
    if (s != KAM_FS_OK || f.type != KAM_NODE_FILE ||
        kam_fs_read(&kam_own.fs, &f, 0, kam_ini, f.size) != KAM_FS_OK)
        kam_halt("KAM: KAM.INI unreadable, halting\n");
    kam_config_parse(kam_ini, f.size, &kam_cfg);
    if (kam_cfg.pw_error)
        kam_halt("KAM: password setting is broken, halting\n");
    kam_theme_finish(&kam_cfg.theme);
    kam_puts("KAM: config entries: ");
    kam_put_u64(kam_cfg.list.count);
    kam_puts(", values ignored: ");
    kam_put_u64(kam_cfg.list.skipped);
    kam_putc('\n');
}

/* The Linux entries of kam_picked, a volume other than our own. */
static void kam_add_vol(kam_u32 *vol) {
    const char *uuid = kam_picked.fs.uuid;
    kam_usize n = 0;
    if (kam_picked.number == kam_own.number || uuid[0] == 0)
        return;
    while (uuid[n])
        n++;
    uuid = kam_list_text(&kam_cfg.list, (const kam_u8 *)uuid, n);
    if (uuid)
        kam_bios_bls(&kam_picked.fs, uuid, ++*vol, &kam_cfg.list);
}

/* The entries that Linux systems write, from every volume. */
static void kam_add_bls(void) {
    kam_usize first = kam_cfg.list.count;
    kam_vols_t w;
    kam_u32 vol = 0;
    kam_bios_bls(&kam_own.fs, "", 0, &kam_cfg.list);
    if (kam_vols_open(&w)) {
        while (kam_vols_next(&w, &kam_picked))
            kam_add_vol(&vol);
    }
    kam_bls_sort(&kam_cfg.list, first);
}

/* 1 = an entry starts this file of our own volume. */
static int kam_listed(const kam_char16 *path) {
    kam_usize i;
    for (i = 0; i < kam_cfg.list.count; i++) {
        const kam_entry_t *e = &kam_cfg.list.entries[i];
        if (e->volume[0] == 0 && kam_path_eq(e->path, path))
            return 1;
    }
    return 0;
}

/* \KAM\KERNEL.ELF needs no KAM.INI entry. */
static void kam_add_default(void) {
    kam_char16 path[KAM_PATH_CHARS];
    kam_node_t f;
    kam_entry_t *e;
    kam_usize i, n;
    if (kam_bios_find(&kam_own.fs, kam_system, KAM_KERNEL_FILE, &f) !=
            KAM_FS_OK ||
        !kam_utf16(path, KAM_PATH_CHARS, kam_system))
        return;
    n = kam_strlen16(path);
    if (!kam_utf16(path + n, KAM_PATH_CHARS - n, KAM_KERNEL_FILE))
        return;
    for (i = 0; path[i]; i++) {
        if (path[i] == '/')
            path[i] = '\\';
    }
    if (kam_listed(path))
        return;
    e = kam_list_add(&kam_cfg.list, KAM_ENTRY_ELF);
    if (!e)
        return;
    e->path = kam_list_path(&kam_cfg.list, path, i);
    e->label = "KERNEL.ELF";
    if (!e->path)
        kam_cfg.list.count--;
}

/* ---------------- encrypted disks ---------------- */

/* The disks that KAM.INI wants open before the menu. */
static void kam_unlock_first(void) {
    kam_luks_t *l;
    kam_u32 i;
    for (i = 0; (l = kam_crypts_get(i)) != 0; i++) {
        if (!l->open && kam_unlock_wanted(&kam_cfg, l))
            kam_unlock_disk(l);
    }
}

/* The disk of an entry. Returns the notice for the menu. */
static const char *kam_unlock_entry(const kam_entry_t *e) {
    kam_luks_t *l;
    kam_u32 i;
    for (i = 0; (l = kam_crypts_get(i)) != 0; i++) {
        if (!l->open && kam_unlock_opens(e, l) && kam_unlock_disk(l))
            return "KAM: the encrypted disk is open";
    }
    return "KAM: the encrypted disk is not open";
}

static void kam_add_unlocks(void) {
    kam_luks_t *l;
    kam_u32 i;
    for (i = 0; (l = kam_crypts_get(i)) != 0; i++) {
        if (!l->open)
            kam_unlock_add(&kam_cfg.list, l);
    }
}

/* The entries of all volumes behind those of KAM.INI. */
static void kam_build_list(kam_list_place_t config) {
    kam_list_back(&kam_cfg.list, config);
    kam_add_bls();
    kam_add_default();
    kam_add_unlocks();
    kam_recovery_add(&kam_cfg.list, 0);
    kam_remember_load(&kam_disk, &kam_own.fs, kam_system,
                      kam_state_paths[kam_home], &kam_cfg.list);
}

/* ---------------- keyboard and time ---------------- */

/* BIOS scan codes of the cursor keys, from 0x47. */
static const kam_u16 kam_scan_keys[] = {
    KAM_KEY_HOME, KAM_KEY_UP,    KAM_KEY_PGUP, 0,
    KAM_KEY_LEFT, 0,             KAM_KEY_RIGHT, 0,
    KAM_KEY_END,  KAM_KEY_DOWN,  KAM_KEY_PGDN, 0,
    KAM_KEY_DELETE};

#define KAM_SCAN_FIRST 0x47u
#define KAM_SCAN_KEYS (sizeof(kam_scan_keys) / sizeof(kam_scan_keys[0]))

/* int 16h result in AX. A cursor key has the ASCII code 0, or 0xE0. */
static kam_u32 kam_key_of(kam_u32 ax) {
    kam_u32 ascii = ax & 0xFFu;
    kam_u32 scan = ((ax >> 8) & 0xFFu) - KAM_SCAN_FIRST;
    if (ascii != 0 && ascii != 0xE0u)
        return ascii;
    return scan < KAM_SCAN_KEYS ? kam_scan_keys[scan] : 0;
}

/* int 16h result of the next key, 0 when none waits. The functions for
 * enhanced keyboards tell the "/" of the number block from the other one. */
static kam_u32 kam_key_ax(void) {
    kam_bios_regs_t r = {0x1100, 0, 0, 0, 0, 0, 0};
    kam_disk.call(&r, 0x16);
    if (r.flags & KAM_FLAG_ZF)
        return 0;
    r.eax = 0x1000;
    kam_disk.call(&r, 0x16);
    return r.eax & 0xFFFFu;
}

/* The next key, 0 when none waits. */
static kam_u32 kam_key(void) {
    return kam_key_of(kam_key_ax());
}

static kam_u8 kam_rtc(kam_u8 reg) {
    kam_cpu_outb(0x70, reg);
    return kam_cpu_inb(0x71);
}

/* Seconds register of the clock chip. BIOS timer ticks get lost while the
 * loader runs with interrupts off. */
static kam_u8 kam_seconds(void) {
    kam_u32 spin = 1000000;
    while ((kam_rtc(0x0A) & 0x80) && --spin) { /* the clock is changing */
    }
    return kam_rtc(0);
}

/* ---------------- menu ---------------- */

static kam_u8 kam_last_second;

static void kam_scr_clear(void *ctx) {
    (void)ctx;
    kam_vga_attr = kam_theme_attr(&kam_cfg.theme, 0);
    kam_cons_cursor(KAM_VGA_ROWS, 0); /* only the editor shows it */
    kam_cons_clear();
}

/* The colors of the theme are for the menu alone. */
static void kam_scr_close(void) {
    kam_vga_attr = KAM_VGA_NORMAL;
    kam_cons_clear();
}

static void kam_scr_print(void *ctx, kam_u32 row, const kam_char16 *line,
                          int selected) {
    (void)ctx;
    kam_cons_row(row, line, selected,
                 kam_theme_attr(&kam_cfg.theme, selected));
}

static kam_u32 kam_scr_key(void *ctx) {
    (void)ctx;
    return kam_key();
}

static int kam_scr_tick(void *ctx) {
    kam_u8 now = kam_seconds();
    int over = now != kam_last_second;
    (void)ctx;
    kam_last_second = now;
    return over;
}

static void kam_scr_cursor(void *ctx, kam_u32 row, kam_u32 col, int on) {
    (void)ctx;
    kam_cons_cursor(on ? row : KAM_VGA_ROWS, col);
}

static const kam_screen_t kam_scr = {
    0,           KAM_VGA_COLS, KAM_VGA_ROWS, kam_scr_clear,
    kam_scr_print, kam_scr_key, kam_scr_tick, kam_scr_cursor};

/* sel: the entry for the countdown. */
static kam_usize kam_menu(const kam_list_t *list, kam_usize timeout,
                          kam_usize sel, const char *notice, int *edit) {
    *edit = 0;
    if (timeout != 0 || sel == KAM_MENU_STAY) {
        kam_last_second = kam_seconds();
        sel = kam_menu_run(&kam_scr, list, timeout, sel, notice, edit);
        /* The editor comes at once, unless a password is in between. */
        if (!*edit || (kam_cfg.has_pw && !list->inner))
            kam_scr_close();
    }
    return sel;
}

/* Change the command line of e, a copy of the entry in the menu. Returns 0
 * when it can start now, or the notice for the menu. */
static const char *kam_edit_entry(kam_entry_t *e) {
    static char line[KAM_CMDLINE_CHARS];
    kam_usize i;
    int start;
    if (e->kind != KAM_ENTRY_LINUX)
        return "KAM: this entry needs UEFI";
    for (i = 0; e->cmdline[i]; i++)
        line[i] = e->cmdline[i];
    line[i] = 0;
    e->cmdline = line;
    start = kam_edit_run(&kam_scr, e->label, line, sizeof(line));
    if (start) /* else the menu comes back */
        kam_scr_close();
    return start ? 0 : "";
}

/* Make e ready to start. Returns 0, or the notice for the menu. */
static const char *kam_prepare_entry(kam_entry_t *e, int edit) {
    static char line[KAM_CMDLINE_CHARS];
    if (e->recovery) {
        if (!kam_recovery_line(line, sizeof(line), e->cmdline,
                               kam_cfg.recovery))
            return "KAM: the command line is too long";
        e->cmdline = line;
    }
    return edit ? kam_edit_entry(e) : 0;
}

/* ---------------- menu of an ISO ---------------- */

static kam_vol_t kam_iso_vol; /* the volume with the ISO */
static kam_loop_t kam_iso_loop;
static kam_blk_t kam_iso_blk;
static kam_fs_t kam_iso_fs;
static kam_list_t kam_iso_list;

/* The volume of an ISO entry. kam_iso_vol keeps it for the kernel, because
 * kam_picked changes with every look at the other volumes. */
static kam_fs_t *kam_iso_volume(const kam_entry_t *e) {
    if (e->volume[0] == 0 || kam_fs_is(&kam_own.fs, e->volume))
        return &kam_own.fs;
    return kam_mount_named(&kam_iso_vol, e->volume) ? &kam_iso_vol.fs : 0;
}

/* Read the entries of the ISO e. Returns 0, or why it cannot start. */
static const char *kam_iso_open(const kam_entry_t *e, kam_usize *def) {
    static kam_iso_host_t host;
    const char *why;
    kam_iso_loop.fs = kam_iso_volume(e);
    if (!kam_iso_loop.fs)
        return "KAM: no such volume on the boot drive";
    if (kam_fs_find(kam_iso_loop.fs, e->path, &kam_iso_loop.file) !=
            KAM_FS_OK ||
        kam_iso_loop.file.type != KAM_NODE_FILE)
        return "KAM: iso file missing";
    kam_loop_blk(&kam_iso_blk, &kam_iso_loop);
    if (kam_udf_windows(&kam_iso_blk))
        return "KAM: a Windows ISO needs UEFI";
    if (kam_iso9660_mount(&kam_iso_fs, &kam_iso_blk) != KAM_FS_OK)
        return "KAM: bad ISO image";
    why = kam_iso_place(kam_iso_loop.fs, e->path, &host);
    if (why)
        return why;
    *def = kam_iso_entries(&kam_iso_fs, &host, "pc", &kam_iso_list);
    return *def == KAM_MENU_STAY ? KAM_ISO_NO_MENU : 0;
}

/* Let the user choose from the entries of the ISO e, with the countdown of
 * the main menu. Returns 0 when e can start, it is the chosen entry then.
 * Else the notice for the main menu. */
static const char *kam_iso_menu(kam_entry_t *e) {
    kam_usize timeout = kam_cfg.timeout, def, sel, i;
    const char *notice = kam_iso_open(e, &def);
    kam_entry_t pick;
    int edit;
    if (notice)
        return notice;
    notice = "";
    do {
        sel = kam_menu(&kam_iso_list, timeout, def, notice, &edit);
        if (sel == KAM_MENU_BACK)
            return "";
        pick = kam_iso_list.entries[sel];
        timeout = KAM_MENU_FOREVER;
        notice = edit ? kam_edit_entry(&pick) : 0;
    } while (notice);
    for (i = 0; i < KAM_ID_BYTES; i++)
        pick.id[i] = e->id[i]; /* STATE remembers the ISO */
    *e = pick;
    return 0;
}

/* ---------------- password ---------------- */

/* Scan codes of AltGr with the keys 1 to =, which are 2 to 13 alone. */
#define KAM_ALT_DIGIT 0x78u
#define KAM_ALT_DIGITS 12u

static kam_u8 kam_key_mods(void) {
    kam_bios_regs_t r = {0x0200, 0, 0, 0, 0, 0, 0};
    kam_disk.call(&r, 0x16);
    return (kam_u8)((r.eax & 0x03u ? KAM_MOD_SHIFT : 0) |
                    (r.eax & 0x40u ? KAM_MOD_CAPS : 0));
}

static void kam_ask_print(void *ctx, const char *text) {
    (void)ctx;
    kam_puts(text);
}

static void kam_ask_star(void *ctx) {
    (void)ctx;
    kam_puts("*");
}

/* A letter or a digit without a character was typed with AltGr. The bytes
 * above ASCII mean something else in each BIOS: only the key counts. */
static void kam_ask_key(void *ctx, kam_press_t *p) {
    kam_u32 ax, code;
    (void)ctx;
    while ((ax = kam_key_ax()) == 0) {
    }
    code = ax >> 8;
    p->key = kam_key_of(ax);
    if (p->key > 0x7Fu && p->key < 0x100u)
        p->key = 0;
    p->mods = kam_key_mods();
    if ((ax & 0xFFu) == 0)
        p->mods |= KAM_MOD_ALTGR;
    if (code - KAM_ALT_DIGIT < KAM_ALT_DIGITS)
        code -= KAM_ALT_DIGIT - 2u;
    p->code = (kam_u8)code;
}

static const kam_asker_t *kam_asker(void) {
    static kam_asker_t a;
    a.print = kam_ask_print;
    a.star = kam_ask_star;
    a.key = kam_ask_key;
    a.map = &kam_keyboard;
    return &a;
}

/* The installer writes it into the boot code, because KAM.INI may be on an
 * encrypted disk. */
static void kam_boot_keyboard(const char *name) {
    kam_text_t t = {(const kam_u8 *)name, 0};
    while (name[t.n])
        t.n++;
    kam_keymap_use(&kam_keyboard, kam_keymap_find(t));
}

static void kam_password_gate(void) {
    if (kam_cfg.has_pw && !kam_password_ask(&kam_cfg, kam_asker()))
        kam_halt("KAM: access denied\n");
}

/* ---------------- kernel ---------------- */

/* Segments must stay clear of the loader below 1MB, of the file they come
 * from and of this program above it, and in RAM the BIOS calls free. Nothing
 * else owns memory here, so nobody would report a conflict. */
static int kam_segments_ok(const kam_seg_t *segs, kam_usize n, kam_u64 file) {
    kam_usize i;
    for (i = 0; i < n; i++) {
        kam_u64 end = segs[i].paddr + segs[i].memsz;
        if (segs[i].paddr < KAM_KERNEL_MIN || end > file ||
            !kam_memmap_holds(kam_map(), segs[i].paddr, segs[i].memsz,
                              KAM_MEM_FREE))
            return 0;
    }
    return 1;
}

/* Read the file to the top of the usable RAM, so that the kernel can have
 * everything below it. Returns 0, or why it failed. */
static const char *kam_load_file(kam_fs_t *fs, const kam_char16 *path,
                                 kam_u64 *at, kam_usize *size) {
    kam_node_t f;
    kam_fs_status_t s = kam_fs_find(fs, path, &f);
    if (s == KAM_FS_MISSING || (s == KAM_FS_OK && f.type != KAM_NODE_FILE))
        return "KAM: kernel file missing";
    if (s != KAM_FS_OK)
        return "KAM: kernel file unreadable";
    *at = f.size >= kam_top ? 0
                            : kam_memmap_top(kam_map(), f.size + 1,
                                             KAM_KERNEL_MIN, kam_top);
    if (*at == 0)
        return "KAM: kernel file does not fit in free RAM";
    if (kam_fs_read(fs, &f, 0, (kam_u8 *)*at, f.size) != KAM_FS_OK)
        return "KAM: kernel file unreadable";
    *size = f.size;
    return 0;
}

static const char *kam_boot_linux(const kam_entry_t *e, kam_fs_t *fs) {
    kam_linux_boot_t b;
    b.map = kam_map();
    b.top = kam_top;
    b.fs = fs;
    b.path = e->path;
    b.initrd = e->initrd;
    b.cmdline = e->cmdline;
    kam_puts("KAM: starting Linux.\n");
    b.row = kam_vga_row;
    return kam_bios_linux(&b);
}

static const char *kam_boot_elf(const kam_entry_t *e, kam_fs_t *fs) {
    kam_seg_t segs[KAM_ELF_MAXSEG];
    kam_usize nseg = 0, size = 0;
    kam_u64 file = 0, entry;
    const char *why = kam_load_file(fs, e->path, &file, &size);
    if (why)
        return why;
    entry = kam_elf_prepare((const kam_u8 *)file, size, segs, &nseg);
    if (entry == 0)
        return "KAM: bad kernel ELF";
    if (!kam_segments_ok(segs, nseg, file))
        return "KAM: kernel does not fit in free RAM";
    kam_elf_commit((const kam_u8 *)file, segs, nseg);
    kam_puts("KAM: jumping to kernel.\n");
    kam_crypts_wipe();
    ((kam_kernel_fn)entry)(kam_map());
    kam_halt("KAM: kernel returned, halting.\n");
    return "";
}

/* Only returns when the entry cannot start, with the reason. */
static const char *kam_boot(const kam_entry_t *e, kam_fs_t *fs) {
    kam_node_t f;
    if (!fs)
        return "KAM: no such volume on the boot drive";
    if (kam_fs_find(fs, e->path, &f) == KAM_FS_OK)
        kam_remember_start(&kam_disk, e);
    return e->kind == KAM_ENTRY_LINUX ? kam_boot_linux(e, fs)
                                      : kam_boot_elf(e, fs);
}

/* Start the entry of the main menu. Returns the notice for the menu. */
static const char *kam_start_entry(kam_entry_t *e, int edit) {
    const char *why = kam_prepare_entry(e, edit);
    if (why)
        return why;
    if (e->kind == KAM_ENTRY_ISO) {
        why = kam_iso_menu(e);
        return why ? why : kam_boot(e, &kam_iso_fs);
    }
    if (e->kind != KAM_ENTRY_ELF && e->kind != KAM_ENTRY_LINUX)
        return "KAM: this entry needs UEFI";
    return kam_boot(e, kam_entry_volume(e));
}

/* Tables of pointers hold addresses for a program at 0. */
static void kam_relocate(void) {
    kam_u64 base = (kam_u64)kam_core_base;
    const kam_rela_t *r;
    for (r = kam_rela_start; r < kam_rela_end; r++) {
        if ((kam_u32)r->info != KAM_RELA_RELATIVE)
            kam_halt("KAM: the main program is damaged, halting\n");
        *(kam_u64 *)(base + r->offset) = base + r->addend;
    }
}

/* load.c calls the first byte after the header, see the linker script. */
__attribute__((section(".text.entry"))) void
kam_bios_main(const kam_handoff_t *hand) {
    kam_list_place_t config;
    kam_usize timeout;
    const char *notice = "";
    kam_u8 *p;
    for (p = kam_bss_start; p < kam_bss_end; p++)
        *p = 0;
    kam_relocate();
    kam_top = hand->base;

    kam_cons_init();
    kam_puts("KAM BIOS stage2\n");
    kam_print_e820(kam_map());
    kam_boot_keyboard(hand->config_keyboard);
    kam_open_volume(hand);
    kam_load_config();
    kam_keymap_use(&kam_keyboard, kam_cfg.keyboard);
    config = kam_list_here(&kam_cfg.list);
    kam_unlock_first();
    kam_build_list(config);
    if (kam_menu_empty(&kam_cfg.list))
        kam_halt("KAM: nothing bootable found, halting\n");
    /* An entry that cannot start leads back to the menu. */
    for (timeout = kam_cfg.timeout;; timeout = KAM_MENU_FOREVER) {
        int edit;
        kam_usize sel = kam_menu(&kam_cfg.list, timeout,
                                 kam_state_default(&kam_cfg), notice, &edit);
        kam_entry_t e = kam_cfg.list.entries[sel];
        if (e.kind == KAM_ENTRY_UNLOCK) {
            notice = kam_unlock_entry(&e);
            kam_build_list(config);
            continue;
        }
        kam_password_gate(); /* counts for one start, also an edited one */
        notice = kam_start_entry(&e, edit);
    }
}
