/* Host tests of the reader for loopback.cfg (src/core/grubcfg.c). The
 * scripts use what the ISOs of Debian, Ubuntu, Arch and Fedora use. What they
 * mean comes from the manual of GRUB (shell-like scripting, menuentry,
 * search, probe), and what the systems want on their command line from
 * live-boot(7), dracut.cmdline(7) and the README of archiso. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kam/grubcfg.h"
#include "kam/isolive.h"
#include "kam/menu.h"

static int fails;

#define CHECK(c)                                                           \
    do {                                                                   \
        if (!(c)) {                                                        \
            printf("FAIL %d: %s\n", __LINE__, #c);                         \
            fails++;                                                       \
        }                                                                  \
    } while (0)

/* ---------------- an ISO in memory ---------------- */

typedef struct file {
    const char *name; /* below / */
    const char *data;
    size_t size;
} file_t;

#define FILES 40
static file_t files[FILES];
static int file_count;

static kam_fs_status_t mem_next(kam_fs_t *fs, const kam_node_t *dir,
                                kam_u64 *pos, kam_dirent_t *out) {
    (void)fs;
    (void)dir;
    if (*pos >= (kam_u64)file_count)
        return KAM_FS_MISSING;
    memset(out, 0, sizeof(*out));
    strcpy(out->name, files[*pos].name);
    out->node.type = files[*pos].data ? KAM_NODE_FILE : KAM_NODE_DIR;
    out->node.id = *pos;
    out->node.size = files[*pos].size;
    (*pos)++;
    return KAM_FS_OK;
}

static kam_fs_status_t mem_stat(kam_fs_t *fs, kam_node_t *n) {
    (void)fs;
    (void)n;
    return KAM_FS_OK;
}

static kam_fs_status_t mem_read(kam_fs_t *fs, const kam_node_t *n, kam_u64 at,
                                kam_u8 *dst, kam_u64 count) {
    (void)fs;
    memcpy(dst, files[n->id].data + at, count);
    return KAM_FS_OK;
}

static const kam_fs_ops_t mem_ops = {mem_next, mem_stat, mem_read, 0, 0};
static kam_fs_t fs;
static kam_list_t list;
static kam_usize def;
static kam_iso_src_t src;

/* Directories have no content of their own: every one shows all files. */
static void add(const char *name, const char *data) {
    files[file_count].name = name;
    files[file_count].data = data;
    files[file_count++].size = data ? strlen(data) : 0;
}

static void start(void) {
    file_count = 0;
    add("boot", 0);
    add("grub", 0);
}

static void run(void) {
    memset(&fs, 0, sizeof(fs));
    memset(&list, 0, sizeof(list));
    fs.ops = &mem_ops;
    fs.root.type = KAM_NODE_DIR;
    fs.root.top = 1;
    src.iso = &fs;
    src.path = "/iso/live.iso";
    src.uuid = "1234-ABCD";
    src.platform = "efi";
    src.cpu = "x86_64";
    def = kam_grubcfg_read(&src, &list);
}

static void read_script(const char *script) {
    start();
    add("loopback.cfg", script);
    run();
}

static int path_is(const kam_char16 *p, const char *want) {
    while (*want && *p == (kam_char16)(kam_u8)*want) {
        p++;
        want++;
    }
    return *p == 0 && *want == 0;
}

/* Entry i starts this kernel, initrd and command line. */
static int starts(kam_usize i, const char *label, const char *kernel,
                  const char *initrd, const char *line) {
    const kam_entry_t *e = &list.entries[i];
    int ok = i < list.count && e->kind == KAM_ENTRY_LINUX &&
             strcmp(e->label, label) == 0 && path_is(e->path, kernel) &&
             path_is(e->initrd, initrd) && strcmp(e->cmdline, line) == 0;
    if (!ok && i < list.count)
        printf("entry %d: \"%s\" options \"%s\"\n", (int)i, e->label,
               e->cmdline);
    return ok;
}

/* ---------------- whole files ---------------- */

/* The way of Ubuntu: the entries are in the file itself. */
static void test_two_entries(void) {
    read_script("\nmenuentry \"Try it\" {\n"
                "\tset gfxpayload=keep\n"
                "\tlinux\t/live/kernel  iso-scan/filename=${iso_path} --- "
                "quiet\n"
                "\tinitrd\t/live/initrd\n"
                "}\n"
                "menuentry \"Safe graphics\" {\n"
                "\tlinux /live/kernel nomodeset iso-scan/filename=${iso_path}\n"
                "\tinitrd /live/ucode.img /live/initrd\n"
                "}\n");
    CHECK(list.count == 2 && def == 0);
    CHECK(starts(0, "Try it", "\\live\\kernel", "\\live\\initrd",
                 "iso-scan/filename=/iso/live.iso --- quiet"));
    CHECK(starts(1, "Safe graphics", "\\live\\kernel", "\\live\\ucode.img",
                 "nomodeset iso-scan/filename=/iso/live.iso"));
    CHECK(path_is(kam_path_next(list.entries[1].initrd), "\\live\\initrd"));
    CHECK(kam_path_next(kam_path_next(list.entries[1].initrd))[0] == 0);
}

/* The way of Debian: other files, comments, conditions, submenus. */
static void test_other_files(void) {
    start();
    add("loopback.cfg", "source /boot/grub/grub.cfg\n");
    add("config.cfg", "set default=0\n"
                      "if [ x$feature_path = xy ] ; then\n font=a\n"
                      "else\n font=$prefix/b\nfi\n"
                      "if loadfont $font ; then\n set mode=font\n"
                      "else\n set mode=plain\nfi\n"
                      "insmod png\nplay 960 440 1 0 4 440 1\n");
    add("sub.cfg", "menuentry 'In a file' {\n linux /k boot=live "
                   "findiso=${iso_path} $mode\n initrd /i\n}\n");
    add("grub.cfg",
        "source\t/boot/grub/config.cfg\n"
        "# Live boot\n"
        "menuentry \"Live\" --hotkey=l {\n"
        "\tlinux\t/k boot=live quiet findiso=${iso_path}\n\tinitrd\t/i\n}\n"
        "menuentry \"Fail-safe\" {\n"
        "\tlinux /k boot=live nosmp\n\tinitrd /i\n}\n"
        "# menuentry \"Not there\" {\n# linux /no\n# }\n"
        "if true; then\nsource /boot/grub/none.cfg\n"
        "submenu 'More ...' --hotkey=a {\n source /boot/grub/sub.cfg\n}\nfi\n"
        "submenu 'Utilities...' {\n"
        "\tif false; then\n\t\tsource /boot/grub/sub.cfg\n\tfi\n"
        "\tif [ \"${grub_platform}\" = \"efi\" ]; then\n"
        "\t\tmenuentry \"Firmware\" --hotkey=f {\n\t\t\tfwsetup\n\t\t}\n"
        "\tfi\n}\n");
    run();
    CHECK(list.count == 5 && def == 0);
    CHECK(starts(0, "Live", "\\k", "\\i",
                 "boot=live quiet findiso=/iso/live.iso"));
    CHECK(starts(1, "Fail-safe", "\\k", "\\i",
                 "boot=live nosmp findiso=/iso/live.iso"));
    CHECK(list.entries[2].kind == KAM_ENTRY_MENU &&
          strcmp(list.entries[2].label, "More ...") == 0);
    CHECK(starts(3, "In a file", "\\k", "\\i",
                 "boot=live findiso=/iso/live.iso plain"));
    CHECK(list.entries[0].menu == 0 && list.entries[2].menu == 0 &&
          list.entries[3].menu == list.entries[2].opens);
    CHECK(list.entries[4].kind == KAM_ENTRY_MENU); /* empty: not shown */
}

/* The way of Arch: the UUID of the disk below, the platform, --id. */
static void test_disk_below(void) {
    read_script(
        "search --no-floppy --set=img_dev --file \"${iso_path}\"\n"
        "probe --set img_uuid --fs-uuid \"${img_dev}\"\n"
        "if [ \"${grub_platform}\" == 'pc' ]; then\n    platform='BIOS'\n"
        "elif [ \"${grub_platform}\" == 'efi' ]; then\n    platform='UEFI'\n"
        "else\n    platform=\"${grub_cpu}-${grub_platform}\"\nfi\n"
        "if [ \"${grub_platform}\" == 'efi' ]; then\n"
        "    if [ \"${grub_cpu}\" == 'i386' ]; then\n  arch='ia32'\n"
        "    elif [ \"${grub_cpu}\" == 'x86_64' ]; then\n  arch='x64'\n"
        "    fi\nfi\n"
        "default=second\n"
        "menuentry \"Install (${platform})\" --class arch --id 'first' {\n"
        "    linux /k dev=UUID=${img_uuid} loop=\"${iso_path}\" \n"
        "    initrd /i\n}\n"
        "menuentry \"Speech\" --hotkey s --class a --id 'second' {\n"
        "    linux /k dev=UUID=${img_uuid} loop=\"${iso_path}\" a=on \n"
        "    initrd /i\n}\n"
        "if [ \"${grub_platform}\" == 'efi' -a -f \"/boot/test${arch}.efi\" ]"
        "; then\n    menuentry 'Memory' {\n linux /boot/test${arch}.efi\n }\n"
        "elif [ \"${grub_platform}\" == 'pc' -a -f '/boot/test' ]; then\n"
        "    menuentry 'Memory' {\n linux /boot/test\n }\nfi\n"
        "menuentry 'Shell' {\n chainloader /shell${arch}.efi\n}\n"
        "menuentry 'Off' { echo 'Off...'; halt; }\n");
    CHECK(list.count == 2 && def == 1);
    CHECK(starts(0, "Install (UEFI)", "\\k", "\\i",
                 "dev=UUID=1234-ABCD loop=/iso/live.iso"));
    CHECK(starts(1, "Speech", "\\k", "\\i",
                 "dev=UUID=1234-ABCD loop=/iso/live.iso a=on"));
}

/* A program without an initrd needs no ISO: a memory test. */
static void test_program(void) {
    start();
    add("test.efi", "x");
    add("loopback.cfg",
        "if [ \"$grub_platform\" = efi -a -f /boot/test.efi ]; then\n"
        "menuentry M { linux /boot/test.efi }\nfi\n"
        "if [ ! -f /boot/none ]; then menuentry N { linux /n; }; fi\n"
        "if [ -f /boot/none -o -z \"$x\" ]; then menuentry O { linux /o; }\n"
        "fi\nif [ -d /boot -a -n \"$x\" ]; then menuentry P { linux /p; }\n"
        "fi\n");
    run();
    CHECK(list.count == 3);
    CHECK(starts(0, "M", "\\boot\\test.efi", "", ""));
    CHECK(starts(1, "N", "\\n", "", ""));
    CHECK(starts(2, "O", "\\o", "", ""));
}

/* The way of Fedora: ($root), a function, a value with a space, and an
 * option for the ISO that is not in the file. */
static void test_dracut(void) {
    read_script(
        "set default=\"1\"\n"
        "if [ \"$grub_platform\" == \"efi\" ]; then\n"
        "\tfunction load_video {\n\t\tinsmod efi_gop\n\t}\n"
        "\tset basic=\"nomodeset vga=791\"\n"
        "else\n\tfunction load_video {\n\t\tinsmod all\n\t}\nfi\n"
        "load_video\nsearch --file --set=root /boot/grub/loopback.cfg\n"
        "menuentry \"Start\" --class f {\n"
        "\tlinux ($root)/k quiet rhgb  root=live:CDLABEL=F-44 rd.live.image\n"
        "\tinitrd ($root)/i\n}\n"
        "menuentry \"Test & start\" {\n"
        "\tlinux ($root)/k root=live:CDLABEL=F-44 rd.live.check\n"
        "\tinitrd ($root)/i\n}\n"
        "submenu \"Trouble -->\" {\n"
        "\tmenuentry \"Basic\" {\n"
        "\t\tlinux ($root)/k root=live:CDLABEL=F-44 ${basic}\n"
        "\t\tinitrd ($root)/i\n\t}\n}\n");
    CHECK(list.count == 4 && def == 1);
    CHECK(starts(0, "Start", "\\k", "\\i",
                 "quiet rhgb root=live:CDLABEL=F-44 rd.live.image "
                 "iso-scan/filename=/iso/live.iso"));
    CHECK(starts(1, "Test & start", "\\k", "\\i",
                 "root=live:CDLABEL=F-44 rd.live.check "
                 "iso-scan/filename=/iso/live.iso"));
    CHECK(starts(3, "Basic", "\\k", "\\i",
                 "root=live:CDLABEL=F-44 nomodeset vga=791 "
                 "iso-scan/filename=/iso/live.iso"));
}

static void test_second_place(void) {
    file_count = 0;
    add("boot", 0);
    add("grub2", 0);
    add("loopback.cfg", "menuentry A { linux /a; }\n");
    run();
    CHECK(list.count == 1 && def == 0);
}

/* ---------------- the language ---------------- */

static void test_words(void) {
    read_script("set a='x $y'\nset b=\"q \\\"$a\\\" \\$\"\n"
                "menuentry \"A\"' b' {\n"
                "linux /k one\\ two  \"$b\" three=\"\" $none \\\n four '#' # c\n"
                "}\n");
    CHECK(starts(0, "A b", "\\k", "",
                 "\"one two\" \"q \"x $y\" $\" three= four #"));
}

static void test_default(void) {
#define TWO "menuentry A --id a { linux /a; }\nmenuentry B { linux /b; }\n"
    read_script(TWO "set default=1\n");
    CHECK(def == 1);
    read_script("default=B\n" TWO);
    CHECK(def == 1);
    read_script("default=7\n" TWO);
    CHECK(def == 0);
    /* Entries that KAM leaves out count too. */
    read_script("default=2\nmenuentry X { halt; }\n" TWO);
    CHECK(list.count == 2 && def == 1);
    /* A submenu stands for its first entry. */
    read_script("default=1\nmenuentry X { linux /x; }\nsubmenu S {\n" TWO "}\n");
    CHECK(list.count == 4 && def == 2);
}

static void test_deeper_submenu(void) {
    read_script("submenu S {\n menuentry A { linux /a; }\n submenu T {\n"
                "  menuentry B { linux /b; }\n }\n}\n"
                "menuentry C { linux /c; }\n");
    CHECK(list.count == 4);
    CHECK(list.entries[2].menu == list.entries[0].opens);
    CHECK(list.entries[3].menu == 0);
}

/* The system would not find the ISO, or KAM cannot know all of it. */
static void test_left_out(void) {
    char *big = malloc(6000);
    static char script[8000];
    read_script("menuentry A {\n linux /a root=/dev/sr0\n initrd /i\n}\n"
                "menuentry B {\n linux a.cfg\n}\n"
                "menuentry C {\n initrd /i\n}\n"
                "menuentry D {\n linux /d\n}\n");
    CHECK(list.count == 1 && starts(0, "D", "\\d", "", ""));
    if (!big)
        exit(1);
    memset(big, 'x', 5000);
    big[5000] = 0;
    snprintf(script, sizeof(script),
             "menuentry A { linux /a %s; }\nmenuentry B { linux /b; }\n", big);
    read_script(script);
    CHECK(list.count == 1 && starts(0, "B", "\\b", "", ""));
    free(big);
    /* No UUID: the entries would wait for nothing. */
    start();
    add("loopback.cfg", "search --set=d --file $iso_path\n"
                        "probe --set u --fs-uuid $d\n"
                        "menuentry A { linux /a dev=$u; }\n");
    run();
    CHECK(list.count == 1);
    src.uuid = "";
    list.count = 0;
    CHECK(kam_grubcfg_read(&src, &list) == KAM_MENU_STAY && list.count == 0);
}

static void test_paths(void) {
    CHECK(kam_grubcfg_path_ok("/iso/live-13.8_x+y@z.iso"));
    CHECK(kam_grubcfg_path_ok("/\xC5\x9F.iso"));
    CHECK(!kam_grubcfg_path_ok("/my isos/a.iso"));
    CHECK(!kam_grubcfg_path_ok("/a\"b.iso"));
    CHECK(!kam_grubcfg_path_ok("/a$b.iso"));
}

/* ---------------- the volume with the ISO ---------------- */

static const char *default_dir;
static int locked;

static kam_fs_status_t mem_system(kam_fs_t *f, kam_u64 *pos, char *path,
                                  kam_usize cap) {
    (void)f;
    if ((*pos)++ > 0 || strlen(default_dir) >= cap)
        return KAM_FS_MISSING;
    strcpy(path, default_dir);
    return KAM_FS_OK;
}

static int mem_place(void *ctx, kam_u64 *lba) {
    (void)ctx;
    (void)lba;
    return locked;
}

static const char *place(const kam_char16 *path, kam_iso_host_t *h) {
    static const kam_fs_ops_t ops = {mem_next, mem_stat, mem_read, 0,
                                     mem_system};
    static kam_blk_t blk;
    static kam_fs_t host;
    host.blk = &blk;
    host.ops = &ops;
    blk.place = mem_place;
    strcpy(host.uuid, "1234-ABCD");
    return kam_iso_place(&host, path, h);
}

/* Linux mounts the default subvolume of btrfs: the path starts there. An
 * encrypted disk is closed for the live system. */
static void test_place(void) {
    static kam_iso_host_t h;
    default_dir = "";
    locked = 0;
    CHECK(place(u"\\@home\\a.iso", &h) == 0);
    CHECK(strcmp(h.path, "/@home/a.iso") == 0);
    CHECK(strcmp(h.uuid, "1234-ABCD") == 0);
    default_dir = "/@";
    CHECK(place(u"\\@\\iso\\a.iso", &h) == 0);
    CHECK(strcmp(h.path, "/iso/a.iso") == 0);
    CHECK(place(u"\\@home\\a.iso", &h) != 0);
    default_dir = "";
    CHECK(place(u"\\my isos\\a.iso", &h) != 0);
    locked = 1;
    CHECK(place(u"\\a.iso", &h) != 0);
    /* A volume that KAM cannot read itself has no UUID here. */
    CHECK(kam_iso_place(0, u"\\a.iso", &h) == 0);
    CHECK(strcmp(h.path, "/a.iso") == 0 && h.uuid[0] == 0);
}

/* Esc: out of a submenu, then out of the menu of the ISO. The main menu of
 * KAM has nothing around it. */
static void test_leave(void) {
    static kam_menu_t m;
    read_script("menuentry A { linux /a; }\nsubmenu S {\n"
                "menuentry B { linux /b; }\n}\n");
    list.inner = 1;
    kam_menu_init(&m, &list, 5);
    CHECK(kam_menu_input(&m, '2') == KAM_MENU_STAY && m.open != 0);
    CHECK(kam_menu_input(&m, KAM_KEY_ESC) == KAM_MENU_STAY && m.open == 0);
    CHECK(kam_menu_input(&m, KAM_KEY_ESC) == KAM_MENU_BACK);
    list.inner = 0;
    CHECK(kam_menu_input(&m, KAM_KEY_ESC) == KAM_MENU_STAY);
}

/* ---------------- hostile files ---------------- */

static void refused(const char *script) {
    read_script(script);
    if (list.count != 0 || def != KAM_MENU_STAY) {
        printf("FAIL: not refused: %.60s\n", script);
        fails++;
    }
}

static void test_broken(void) {
    static char deep[4000];
    int i;
    refused("");
    refused("menuentry A {\n linux /a\n");         /* no end */
    refused("menuentry A { linux /a; }\n}\n");     /* one too many */
    refused("menuentry A { linux '/a; }\n");       /* open quote */
    refused("if true; then menuentry A { linux /a; }\n");
    refused("menuentry A { linux /a; }\nfi\n");
    refused("menuentry A { linux /a; }\nsource /boot/grub/loopback.cfg\n");
    deep[0] = 0;
    for (i = 0; i < 100; i++)
        strcat(deep, "if true; then\n");
    refused(deep);
    start();
    run();
    CHECK(list.count == 0 && def == KAM_MENU_STAY); /* no file */
}

static void test_too_many(void) {
    static char script[20000];
    int i;
    script[0] = 0;
    for (i = 0; i < 300; i++)
        strcat(script, "menuentry A { linux /a b; }\n");
    read_script(script);
    CHECK(list.count == KAM_LIST_MAX && def == 0);
}

/* Any bytes, and real words in any order: the reader must end and stay
 * inside of its buffers. */
static void test_random(void) {
    static const char *const words[] = {
        "menuentry ", "submenu ", "{\n", "}\n", "if ", "then ", "else\n",
        "elif ", "fi\n", "linux /a ", "initrd /b ", "set x=", "$x", "${x",
        "}", "\"", "'", "\\", "\n", ";", "[ ", " ]", "-a ", "! ", "source ",
        "/boot/grub/loopback.cfg ", "search --set=x --file ", "probe --set ",
        "$iso_path ", "for ", "done\n", "#", "\\\n", "default=", "title "};
    static char script[3000];
    unsigned long long r = 7;
    int i, k;
    for (i = 0; i < 60000; i++) {
        size_t n = 0;
        for (k = 0; k < 60 && n < sizeof(script) - 40; k++) {
            r ^= r << 13;
            r ^= r >> 7;
            r ^= r << 17;
            if (r % 11 == 0) {
                script[n++] = (char)(r >> 32);
            } else {
                const char *w =
                    words[(r >> 8) % (sizeof(words) / sizeof(words[0]))];
                memcpy(script + n, w, strlen(w));
                n += strlen(w);
            }
        }
        script[n] = 0;
        start();
        add("loopback.cfg", script);
        files[file_count - 1].size = n;
        run();
        if (def != KAM_MENU_STAY && def >= list.count) {
            printf("FAIL: default outside of the list\n");
            fails++;
        }
    }
}

int main(void) {
    test_two_entries();
    test_other_files();
    test_disk_below();
    test_program();
    test_dracut();
    test_second_place();
    test_words();
    test_default();
    test_deeper_submenu();
    test_left_out();
    test_paths();
    test_place();
    test_leave();
    test_broken();
    test_too_many();
    test_random();
    if (fails == 0)
        printf("unit_grubcfg: all tests passed\n");
    return fails != 0;
}
