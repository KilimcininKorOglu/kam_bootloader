/* KAM-ATTACH: runs inside of the Windows setup, before the setup itself. It
 * finds the ISO file that KAM started from and attaches it as a CD drive
 * again. KAM writes the path and the size of the ISO into its copy of this
 * program (winiso.h). No C library, only calls of Windows. */

#include "kam/winiso.h"

#define KAM_IMPORT __declspec(dllimport)
#define KAM_NO_FILE 0xFFFFFFFFu
#define KAM_DIRECTORY 0x10u
#define KAM_DRIVE_CD 5u
#define KAM_NO_HANDLE ((kam_win_handle_t)~0ull)
#define KAM_VOLUME_CHARS 64u /* "\\\\?\\Volume{...}\\" has 49 */
#define KAM_TRIES 60 /* seconds, for slow USB disks */

typedef void *kam_win_handle_t;

typedef struct kam_win_file_info {
    kam_u32 attributes;
    kam_u32 times[6];
    kam_u32 size_high;
    kam_u32 size_low;
} kam_win_file_info_t;

typedef struct kam_storage_type {
    kam_u32 device;
    kam_u8 vendor[16];
} kam_storage_type_t;

typedef struct kam_version_1 {
    kam_u32 version;
    kam_u32 value;
} kam_version_1_t;

KAM_IMPORT kam_win_handle_t GetStdHandle(kam_u32 which);
KAM_IMPORT int WriteFile(kam_win_handle_t f, const void *buf, kam_u32 n,
                         kam_u32 *done, void *overlapped);
KAM_IMPORT int GetFileAttributesExW(const kam_char16 *path, int level,
                                    kam_win_file_info_t *info);
KAM_IMPORT kam_u32 GetFileAttributesW(const kam_char16 *path);
KAM_IMPORT kam_u32 GetDriveTypeW(const kam_char16 *root);
KAM_IMPORT kam_win_handle_t FindFirstVolumeW(kam_char16 *name, kam_u32 chars);
KAM_IMPORT int FindNextVolumeW(kam_win_handle_t list, kam_char16 *name,
                               kam_u32 chars);
KAM_IMPORT int FindVolumeClose(kam_win_handle_t list);
KAM_IMPORT void Sleep(kam_u32 milliseconds);
KAM_IMPORT kam_u32 OpenVirtualDisk(const kam_storage_type_t *type,
                                   const kam_char16 *path, kam_u32 access,
                                   kam_u32 flags,
                                   const kam_version_1_t *parameters,
                                   kam_win_handle_t *disk);
KAM_IMPORT kam_u32 AttachVirtualDisk(kam_win_handle_t disk, void *security,
                                     kam_u32 flags, kam_u32 provider_flags,
                                     const kam_version_1_t *parameters,
                                     void *overlapped);

/* volatile: KAM changes it after the compiler saw it. */
static volatile kam_win_target_t kam_target = {
    {'K', 'A', 'M', '-', 'I', 'S', 'O', '-', 'T', 'A', 'R', 'G', 'E', 'T',
     '-', '1'},
    0,
    {0}};

static void kam_say(const char *s) {
    kam_u32 n = 0, done = 0;
    while (s[n])
        n++;
    WriteFile(GetStdHandle((kam_u32)-11), s, n, &done, 0);
}

static void kam_say_number(kam_u32 v) {
    char text[9];
    int i;
    for (i = 0; i < 8; i++)
        text[i] = "0123456789ABCDEF"[v >> (28 - 4 * i) & 15];
    text[8] = 0;
    kam_say(text);
}

/* The file on one volume, with the size of the ISO. */
static int kam_is_there(const kam_char16 *path) {
    kam_win_file_info_t info;
    return GetFileAttributesExW(path, 0, &info) &&
           !(info.attributes & KAM_DIRECTORY) &&
           ((kam_u64)info.size_high << 32 | info.size_low) == kam_target.bytes;
}

/* Put the path of the ISO behind the name of a volume, which ends with a
 * backslash as the path starts with one. */
static void kam_join(kam_char16 *path) {
    int n = 0, i;
    while (path[n])
        n++;
    for (i = 1; i < (int)KAM_WIN_PATH; i++)
        path[n + i - 1] = kam_target.path[i];
}

/* Look on all volumes, also on those without a drive letter. */
static int kam_look(kam_char16 *path) {
    kam_win_handle_t list = FindFirstVolumeW(path, KAM_VOLUME_CHARS);
    int more = list != KAM_NO_HANDLE, found = 0;
    while (more && !found) {
        kam_join(path);
        found = kam_is_there(path);
        if (!found)
            more = FindNextVolumeW(list, path, KAM_VOLUME_CHARS);
    }
    if (list != KAM_NO_HANDLE)
        FindVolumeClose(list);
    return found;
}

static int kam_find_iso(kam_char16 *path) {
    int tries;
    for (tries = 0; tries < KAM_TRIES; tries++) {
        if (kam_look(path))
            return 1;
        Sleep(1000);
    }
    return 0;
}

/* The drive has to be there before the setup looks for it. */
static int kam_wait_for_disc(void) {
    kam_char16 name[] = {0,   ':', '\\', 's', 'o', 'u', 'r', 'c', 'e', 's',
                         '\\', 'b', 'o', 'o', 't', '.', 'w', 'i', 'm', 0};
    int tries;
    for (tries = 0; tries < KAM_TRIES; tries++) {
        kam_char16 root[4] = {'C', ':', '\\', 0};
        for (; root[0] <= 'Z'; root[0]++) {
            name[0] = root[0];
            if (GetDriveTypeW(root) == KAM_DRIVE_CD &&
                GetFileAttributesW(name) != KAM_NO_FILE)
                return 1;
        }
        Sleep(1000);
    }
    return 0;
}

/* Read only, and the drive stays when this program ends. */
static kam_u32 kam_attach(const kam_char16 *path) {
    static const kam_storage_type_t iso = {
        1, {0xEC, 0x4A, 0x98, 0xEC, 0xF9, 0xA0, 0xE9, 0x47,
            0x90, 0x1F, 0x71, 0x41, 0x5A, 0x66, 0x34, 0x5B}};
    static const kam_version_1_t version = {1, 0};
    kam_win_handle_t disk = 0;
    kam_u32 error =
        OpenVirtualDisk(&iso, path, 0x000D0000u, 0, &version, &disk);
    return error ? error : AttachVirtualDisk(disk, 0, 1 | 4, 0, &version, 0);
}

static int kam_run(void) {
    static kam_char16 path[KAM_VOLUME_CHARS + KAM_WIN_PATH];
    kam_u32 error;
    kam_say("KAM: looking for the ISO file\r\n");
    if (!kam_find_iso(path)) {
        kam_say("KAM: the ISO file is on no disk that Windows can read\r\n");
        return 1;
    }
    error = kam_attach(path);
    if (error) {
        kam_say("KAM: Windows cannot attach the ISO file, error ");
        kam_say_number(error);
        kam_say("\r\n");
        return 1;
    }
    if (!kam_wait_for_disc()) {
        kam_say("KAM: the drive with the ISO file does not appear\r\n");
        return 1;
    }
    return 0;
}

/* The setup starts after this program in any case. When something went wrong
 * it asks for a driver, so the reason stays on the screen for a while. */
void kam_attach_main(void) {
    if (kam_run())
        Sleep(30000);
}
