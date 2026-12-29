#ifndef KAM_FS_H
#define KAM_FS_H

/* Read-only file systems behind one interface. No allocation. A disk is
 * untrusted input: every number from it is checked before use, and every
 * walk has a bound. */

#include "types.h"
#include "blk.h"
#include "efi.h" /* kam_char16 */

#define KAM_NAME_BYTES 768u /* UTF-8, with the terminator */
#define KAM_FS_PATH 1024u
#define KAM_FS_ID 40u

typedef enum kam_fs_status {
    KAM_FS_OK,
    KAM_FS_MISSING,    /* no such file, or the end of a directory */
    KAM_FS_BROKEN,     /* read error, or structures that cannot be right */
    KAM_FS_UNSUPPORTED /* a feature this reader does not have */
} kam_fs_status_t;

typedef enum kam_node_type {
    KAM_NODE_OTHER, /* device, socket, pipe */
    KAM_NODE_FILE,
    KAM_NODE_DIR,
    KAM_NODE_LINK
} kam_node_type_t;

/* One file. Only the file system that made it knows id, at and flags. */
typedef struct kam_node {
    kam_node_type_t type;
    kam_u32 flags;
    kam_u64 id;
    kam_u64 at;
    kam_u64 size;
    int top; /* a directory that Linux may mount as "/": links start there */
} kam_node_t;

typedef struct kam_dirent {
    kam_node_t node;
    char name[KAM_NAME_BYTES]; /* UTF-8 */
    char alt[13];              /* 8.3 name on FAT, or "" */
} kam_dirent_t;

typedef struct kam_fs kam_fs_t;

typedef struct kam_fs_ops {
    /* Next entry of dir. *pos is 0 at the start. */
    kam_fs_status_t (*next)(kam_fs_t *fs, const kam_node_t *dir, kam_u64 *pos,
                            kam_dirent_t *out);
    /* Fill the node of an entry that next returned. */
    kam_fs_status_t (*stat)(kam_fs_t *fs, kam_node_t *node);
    /* n bytes from at, which lie inside of the file. */
    kam_fs_status_t (*read)(kam_fs_t *fs, const kam_node_t *node, kam_u64 at,
                            kam_u8 *dst, kam_u64 n);
    /* The byte address of at in the volume, for a write in place. */
    kam_fs_status_t (*where)(kam_fs_t *fs, const kam_node_t *node,
                             kam_u64 at, kam_u64 *byte);
    /* See kam_fs_system. 0 = the root of the volume is the only place. */
    kam_fs_status_t (*system)(kam_fs_t *fs, kam_u64 *pos, char *path,
                              kam_usize cap);
} kam_fs_ops_t;

typedef struct kam_fat {
    kam_u64 table; /* byte addresses in the volume */
    kam_u64 root;  /* FAT16: fixed root directory */
    kam_u64 data;
    kam_u32 root_bytes;
    kam_u32 root_cluster; /* FAT32 */
    kam_u32 cluster_bytes;
    kam_u32 clusters;
    kam_u32 entry_bytes; /* of one FAT entry: 2 or 4 */
    /* Where the last read or directory step ended. */
    kam_u32 seen_first, seen_index, seen_cluster;
} kam_fat_t;

typedef struct kam_ext {
    kam_u64 blocks;
    kam_u64 first; /* first data block */
    kam_u32 block; /* bytes */
    kam_u32 per_group;
    kam_u32 inodes;
    kam_u32 inodes_per_group;
    kam_u32 inode_bytes;
    kam_u32 desc_bytes;
    kam_u32 compat, incompat, ro_compat;
    kam_u32 first_meta_bg;
    kam_u32 backup[2]; /* groups with a superblock copy (sparse_super2) */
} kam_ext_t;

typedef struct kam_xfs {
    kam_u64 blocks;
    kam_u32 block; /* bytes */
    kam_u32 groups;
    kam_u32 group_blocks;
    kam_u32 group_log; /* bits of a block number inside of a group */
    kam_u32 inode_bytes;
    kam_u32 inode_log; /* bits of an inode number inside of a block */
    kam_u32 dir_bytes; /* of a directory block */
    kam_u32 ftype;     /* 1 = directory entries have a type byte */
    int v5;
} kam_xfs_t;

#define KAM_BTRFS_STRIPES 32u /* of one chunk */
#define KAM_BTRFS_CHUNKS 4u   /* used last */

/* Where a range of logical addresses lies on the disks. */
typedef struct kam_bchunk {
    kam_u64 start;
    kam_u64 length; /* 0 = no chunk */
    kam_u64 type;
    kam_u32 stripes;
    kam_u32 sub;
    kam_u64 dev[KAM_BTRFS_STRIPES];
    kam_u64 at[KAM_BTRFS_STRIPES];
} kam_bchunk_t;

/* The node at the top of a tree. */
typedef struct kam_btree {
    kam_u64 at;
    kam_u64 generation;
    kam_u32 level;
    int system; /* it lies in the chunks of the superblock */
} kam_btree_t;

typedef struct kam_bsubvol {
    kam_u64 id;
    kam_u64 dir; /* inode of its root directory */
    kam_btree_t tree;
} kam_bsubvol_t;

typedef struct kam_btrfs {
    kam_u64 devices;
    kam_u64 self; /* number of the disk that was mounted */
    kam_u64 generation;
    kam_u64 root_dir;
    kam_u32 sector;
    kam_u32 node; /* bytes */
    kam_u32 sum;  /* kind of checksum */
    kam_u32 next_chunk;
    kam_btree_t roots;
    kam_btree_t chunks;
    kam_bsubvol_t subvol; /* used last */
    kam_bchunk_t chunk[KAM_BTRFS_CHUNKS];
    kam_u8 fsid[16];
    kam_u32 system_bytes;
    kam_u8 system[2048]; /* chunks from the superblock */
} kam_btrfs_t;

typedef struct kam_iso9660 {
    int rock;     /* names and links of Rock Ridge */
    kam_u32 skip; /* bytes before the entries of a system use area */
    int joliet;   /* names in UTF-16 */
} kam_iso9660_t;

#define KAM_NT_BLOCK 4096u

typedef struct kam_ntfs {
    kam_u64 clusters;
    kam_u32 cluster; /* bytes */
    kam_u32 record;
    kam_u32 index;     /* bytes of a directory block */
    kam_u64 held[4];   /* number + 1 of the record in buf, 0 = none */
    kam_u8 buf[4][KAM_NT_BLOCK];
    kam_u8 block[KAM_NT_BLOCK]; /* of a directory */
} kam_ntfs_t;

typedef struct kam_exfat {
    kam_u64 table; /* byte addresses in the volume */
    kam_u64 heap;
    kam_u32 cluster; /* bytes */
    kam_u32 clusters;
    /* Where the last step ended. */
    kam_u32 seen_first, seen_index, seen_cluster;
} kam_exfat_t;

typedef struct kam_udf {
    kam_u32 part;  /* first sector of the partition */
    kam_u64 held;  /* number + 1 of the file entry below, 0 = none */
    kam_u8 entry[2048];
} kam_udf_t;

struct kam_fs {
    kam_blk_t *blk;
    const kam_fs_ops_t *ops;
    const char *type;
    int fold; /* names ignore ASCII case: a file system of Windows */
    kam_node_t root;
    char uuid[KAM_FS_ID]; /* as Linux prints it in UUID= */
    char label[257];
    union {
        kam_fat_t fat;
        kam_ext_t ext;
        kam_xfs_t xfs;
        kam_btrfs_t btrfs;
        kam_iso9660_t cd;
        kam_ntfs_t ntfs;
        kam_exfat_t exfat;
        kam_udf_t udf;
    } u;
    kam_dirent_t entry;     /* work space of kam_fs_find */
    char path[KAM_FS_PATH];
    char link[KAM_FS_PATH];
};

/* Find out which file system b holds. MISSING = none that KAM reads. */
kam_fs_status_t kam_fs_mount(kam_fs_t *fs, kam_blk_t *b);

/* The same for an ISO image. Not a part of kam_fs_mount: a CD, or a USB
 * stick made from one, is no volume with entries or a KAM.INI. */
kam_fs_status_t kam_iso9660_mount(kam_fs_t *fs, kam_blk_t *b);

/* Next entry of a directory, with its node filled. "." and ".." are left
 * out. *pos is 0 at the start. */
kam_fs_status_t kam_fs_next(kam_fs_t *fs, const kam_node_t *dir, kam_u64 *pos,
                            kam_dirent_t *out);

/* The directories that may be the root of a Linux system, one per call, as
 * the start of a path: "" on most volumes, on btrfs also those of
 * subvolumes, such as "/@". *pos is 0 at the start. */
kam_fs_status_t kam_fs_system(kam_fs_t *fs, kam_u64 *pos, char *path,
                              kam_usize cap);

/* Follow path ('\' or '/' separators) and its symbolic links, always from
 * the root: no file system here can tell the parent of a directory. */
kam_fs_status_t kam_fs_find(kam_fs_t *fs, const kam_char16 *path,
                            kam_node_t *out);

/* n bytes from at. BROKEN when they do not lie inside of the file. */
kam_fs_status_t kam_fs_read(kam_fs_t *fs, const kam_node_t *node, kam_u64 at,
                            void *dst, kam_u64 n);

/* The disk sector with the 512 bytes of the file from at on, which can be
 * written over. UNSUPPORTED when that would need more than these bytes. */
kam_fs_status_t kam_fs_where(kam_fs_t *fs, const kam_node_t *node, kam_u64 at,
                             kam_u64 *lba);

/* 1 = want is the UUID or the label of the volume, ASCII case ignored for
 * the UUID. */
int kam_fs_is(const kam_fs_t *fs, const char *want);

/* UTF-8 <-> UTF-16. cap counts the terminator. 0 = it does not fit. */
int kam_utf16(kam_char16 *dst, kam_usize cap, const char *src);
int kam_utf8(char *dst, kam_usize cap, const kam_char16 *src);

/* The file systems. The caller cleared fs->u. */
kam_fs_status_t kam_fat_mount(kam_fs_t *fs);
kam_fs_status_t kam_ext_mount(kam_fs_t *fs);
kam_fs_status_t kam_xfs_mount(kam_fs_t *fs);
kam_fs_status_t kam_btrfs_mount(kam_fs_t *fs);
kam_fs_status_t kam_ntfs_mount(kam_fs_t *fs);
kam_fs_status_t kam_exfat_mount(kam_fs_t *fs);

/* Blocks in a row: count of them from the disk block, 0 = a hole. */
typedef struct kam_run {
    kam_u64 block;
    kam_u64 count;
} kam_run_t;

/* Where the block index of a file is, and how many follow it in a row. */
typedef kam_fs_status_t (*kam_fs_map_fn)(kam_fs_t *fs, const kam_node_t *node,
                                         kam_u64 index, kam_run_t *run);

/* The read function of a file system with blocks of that many bytes. A hole
 * reads as zeros. */
kam_fs_status_t kam_fs_read_map(kam_fs_t *fs, kam_fs_map_fn map,
                                kam_u32 block, const kam_node_t *node,
                                kam_u64 at, kam_u8 *dst, kam_u64 n);

/* The type in the mode of a Unix inode. */
kam_node_type_t kam_mode_type(kam_u32 mode);

/* Copy a disk label of n bytes that may end early in NUL or spaces. */
void kam_fs_label(char *dst, const kam_u8 *src, kam_usize n);
/* 16 bytes as 8-4-4-4-12 lower-case hex digits. */
void kam_fs_uuid(char *dst, const kam_u8 *src);

#endif
