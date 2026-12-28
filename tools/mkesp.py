#!/usr/bin/env python3
"""KAM mkesp: build a partitioned ESP disk image in pure python (no mtools).
Usage: mkesp.py --out build/esp.img --x64 build/BOOTX64.EFI [--aa64 build/BOOTAA64.EFI]

Layout: MBR with a bootable FAT16 ESP partition (type 0x0E), optional
second data partition (--data-mb), or a partitionless superfloppy
(--superfloppy, for El Torito EFI boot images). A partition table is
required: OVMF/EDK2 only auto-boot EFI/BOOT/BOOT{ARCH}.EFI from a
partitioned hard disk, not a superfloppy.
"""
import argparse
import os
import struct
import sys
from typing import Dict, List, NamedTuple, Optional, Tuple

SECTOR = 512
PART_START = 2048  # 1MiB alignment, standard for ESPs
RESERVED = 4
FATS = 2
ROOT_ENTRIES = 512
ROOT_SECTORS = ROOT_ENTRIES * 32 // SECTOR
END_OF_CHAIN = 0xFFFF
ATTR_DIR = 0x10
ATTR_FILE = 0x20
ATTR_LFN = 0x0F
LFN_CHARS = 13

FileList = List[Tuple[str, bytes]]


class Geometry(NamedTuple):
    sectors_per_cluster: int
    sectors_per_fat: int
    clusters: int


def cluster_count(total_sectors: int, spc: int, spf: int) -> int:
    return (total_sectors - RESERVED - FATS * spf - ROOT_SECTORS) // spc


def pick_geometry(total_sectors: int) -> Geometry:
    """Cluster size + FAT size: stay FAT16 (4085..65525 clusters)."""
    choices = [(4, 256)]
    for spc in (2, 1):
        fat_bytes = (total_sectors // spc + 2) * 2
        choices.append((spc, -(-fat_bytes // SECTOR)))
    for spc, spf in choices:
        clusters = cluster_count(total_sectors, spc, spf)
        if 4085 <= clusters <= 65525:
            return Geometry(spc, spf, clusters)
    raise RuntimeError('volume size does not fit FAT16')


def split_name(name: str) -> Tuple[str, str]:
    base, dot, ext = name.upper().rpartition('.')
    return (base, ext) if dot else (ext, '')


def fits_short_name(name: str) -> bool:
    base, ext = split_name(name)
    return (1 <= len(base) <= 8 and len(ext) <= 3 and
            '.' not in base and ' ' not in name)


def pack_short_name(base: str, ext: str) -> bytes:
    return (base.ljust(8) + ext.ljust(3)).encode('ascii')


def lfn_checksum(dos11: bytes) -> int:
    s = 0
    for b in dos11:
        s = ((s >> 1) + ((s & 1) << 7) + b) & 0xFF
    return s


def short_record(dos11: bytes, attr: int, cluster: int, size: int) -> bytes:
    rec = bytearray(32)
    rec[0:11] = dos11
    rec[11] = attr
    struct.pack_into('<H', rec, 26, cluster)
    struct.pack_into('<I', rec, 28, size)
    return bytes(rec)


def lfn_records(name: str, dos11: bytes) -> List[bytes]:
    """Long name records in disk order: the record with the end of the name
    comes first and carries the 0x40 flag, record 1 holds the first 13
    characters and sits right before the short record."""
    units = [ord(c) for c in name]
    count = (len(units) + LFN_CHARS - 1) // LFN_CHARS
    room = count * LFN_CHARS
    units = (units + [0x0000] + [0xFFFF] * room)[:room]
    recs = []
    for seq in range(count, 0, -1):
        part = units[(seq - 1) * LFN_CHARS:seq * LFN_CHARS]
        rec = bytearray(32)
        rec[0] = seq | (0x40 if seq == count else 0)
        rec[11] = ATTR_LFN
        rec[13] = lfn_checksum(dos11)
        rec[1:11] = struct.pack('<5H', *part[0:5])
        rec[14:26] = struct.pack('<6H', *part[5:11])
        rec[28:32] = struct.pack('<2H', *part[11:13])
        recs.append(bytes(rec))
    return recs


class Directory:
    """One directory table. It never grows past its initial size."""

    def __init__(self, slots: int, cluster: int) -> None:
        self.slots = slots
        self.cluster = cluster
        self.records: List[bytes] = []
        self.short_names = set()
        self.children: Dict[str, 'Directory'] = {}

    def short_name(self, name: str) -> bytes:
        base, ext = split_name(name)
        if fits_short_name(name):
            return pack_short_name(base, ext)
        base = base.replace('.', '').replace(' ', '')
        for n in range(1, 1000):
            tail = f'~{n}'
            dos11 = pack_short_name(base[:8 - len(tail)] + tail, ext[:3])
            if dos11 not in self.short_names:
                return dos11
        raise RuntimeError('no free short name for ' + name)

    def add(self, name: str, attr: int, cluster: int, size: int) -> None:
        dos11 = self.short_name(name)
        if dos11 in self.short_names:
            raise RuntimeError('duplicate name: ' + name)
        recs = [] if fits_short_name(name) else lfn_records(name, dos11)
        recs.append(short_record(dos11, attr, cluster, size))
        if len(self.records) + len(recs) > self.slots:
            raise RuntimeError('directory is full: ' + name)
        self.short_names.add(dos11)
        self.records += recs

    def add_dot_records(self, parent_cluster: int) -> None:
        self.records.append(short_record(b'.'.ljust(11), ATTR_DIR,
                                         self.cluster, 0))
        self.records.append(short_record(b'..'.ljust(11), ATTR_DIR,
                                         parent_cluster, 0))

    def to_bytes(self) -> bytes:
        return b''.join(self.records).ljust(self.slots * 32, b'\x00')


class FatVolume:
    """One FAT16 volume (no MBR)."""

    def __init__(self, total_sectors: int, hidden_sectors: int) -> None:
        self.geo = pick_geometry(total_sectors)
        self.cluster_bytes = self.geo.sectors_per_cluster * SECTOR
        self.first_data = (RESERVED + FATS * self.geo.sectors_per_fat +
                           ROOT_SECTORS)
        self.vol = bytearray(total_sectors * SECTOR)
        self.vol[0:SECTOR] = self.boot_sector(total_sectors, hidden_sectors)
        self.next_cluster = 2
        self.fat_set(0, 0xFFF8)
        self.fat_set(1, 0xFFFF)
        self.root = Directory(ROOT_ENTRIES, 0)

    def boot_sector(self, total_sectors: int, hidden_sectors: int) -> bytes:
        bpb = bytearray(SECTOR)
        small = total_sectors < 65536
        bpb[0:3] = b'\xEB\x3C\x90'
        bpb[3:11] = b'KAMBOOT '
        struct.pack_into('<H', bpb, 11, SECTOR)
        bpb[13] = self.geo.sectors_per_cluster
        struct.pack_into('<H', bpb, 14, RESERVED)
        bpb[16] = FATS
        struct.pack_into('<H', bpb, 17, ROOT_ENTRIES)
        struct.pack_into('<H', bpb, 19, total_sectors if small else 0)
        bpb[21] = 0xF8
        struct.pack_into('<H', bpb, 22, self.geo.sectors_per_fat)
        struct.pack_into('<H', bpb, 24, 63)
        struct.pack_into('<H', bpb, 26, 255)
        struct.pack_into('<I', bpb, 28, hidden_sectors)
        struct.pack_into('<I', bpb, 32, 0 if small else total_sectors)
        bpb[36] = 0x80
        bpb[38] = 0x29
        struct.pack_into('<I', bpb, 39, 0x4B414D21)
        bpb[43:54] = b'KAM ESP    '
        bpb[54:62] = b'FAT16   '
        bpb[510:512] = b'\x55\xAA'
        return bytes(bpb)

    def fat_set(self, cluster: int, val: int) -> None:
        for f in range(FATS):
            off = (RESERVED + f * self.geo.sectors_per_fat) * SECTOR
            struct.pack_into('<H', self.vol, off + cluster * 2, val)

    def cluster_off(self, cluster: int) -> int:
        return (self.first_data +
                (cluster - 2) * self.geo.sectors_per_cluster) * SECTOR

    def alloc(self, nbytes: int) -> int:
        """Reserve a contiguous chain, return its first cluster."""
        count = max(1, -(-nbytes // self.cluster_bytes))
        start = self.next_cluster
        if start + count > self.geo.clusters + 2:
            raise RuntimeError(
                f'volume is full: {nbytes} bytes need {count} clusters, '
                f'{self.geo.clusters + 2 - start} left')
        for c in range(start, start + count - 1):
            self.fat_set(c, c + 1)
        self.fat_set(start + count - 1, END_OF_CHAIN)
        self.next_cluster += count
        return start

    def write(self, cluster: int, data: bytes) -> None:
        off = self.cluster_off(cluster)
        self.vol[off:off + len(data)] = data

    def subdir(self, parent: Directory, name: str) -> Directory:
        key = name.upper()
        if key not in parent.children:
            child = Directory(self.cluster_bytes // 32,
                              self.alloc(self.cluster_bytes))
            child.add_dot_records(parent.cluster)
            parent.add(name, ATTR_DIR, child.cluster, 0)
            parent.children[key] = child
        return parent.children[key]

    def add_file(self, path: str, data: bytes) -> None:
        *dirs, leaf = path.split('/')
        parent = self.root
        for name in dirs:
            parent = self.subdir(parent, name)
        cluster = self.alloc(len(data))
        self.write(cluster, data)
        parent.add(leaf, ATTR_FILE, cluster, len(data))

    def write_dirs(self, parent: Directory) -> None:
        for child in parent.children.values():
            self.write(child.cluster, child.to_bytes())
            self.write_dirs(child)

    def to_bytes(self) -> bytes:
        self.write_dirs(self.root)
        # The root dir lives in the 32 sectors right before the data region.
        off = (self.first_data - ROOT_SECTORS) * SECTOR
        self.vol[off:off + ROOT_SECTORS * SECTOR] = self.root.to_bytes()
        return bytes(self.vol)


def build_volume(files: FileList, total_sectors: int,
                 hidden_sectors: int) -> bytes:
    """Build one FAT16 volume holding files as (path, data) pairs."""
    vol = FatVolume(total_sectors, hidden_sectors)
    for path, data in files:
        vol.add_file(path, data)
    return vol.to_bytes()


def data_start(esp_sectors: int) -> int:
    """First sector of partition 2: the next 1MB boundary."""
    return -(-(PART_START + esp_sectors) // 2048) * 2048


def build_disk(vol: bytes, vol2: Optional[bytes] = None) -> bytes:
    """Wrap volumes in an MBR partitioned disk: partition 1 bootable ESP,
    optional partition 2 data. vol2 starts on a 1MB boundary."""
    parts = [(0x80, PART_START, vol)]
    if vol2 is not None:
        parts.append((0x00, data_start(len(vol) // SECTOR), vol2))
    _, last_start, last_vol = parts[-1]
    img = bytearray(last_start * SECTOR + len(last_vol))
    struct.pack_into('<I', img, 440, 0x4B414D21)  # disk signature
    for i, (flag, start, data) in enumerate(parts):
        p = 446 + i * 16
        img[p + 0] = flag
        img[p + 1:p + 4] = b'\xFF\xFF\xFF'  # start CHS (LBA-only)
        img[p + 4] = 0x0E                   # FAT16 LBA
        img[p + 5:p + 8] = b'\xFF\xFF\xFF'  # end CHS (LBA-only)
        struct.pack_into('<I', img, p + 8, start)
        struct.pack_into('<I', img, p + 12, len(data) // SECTOR)
        img[start * SECTOR:start * SECTOR + len(data)] = data
    img[510:512] = b'\x55\xAA'
    return bytes(img)


def output_problem(path: str, force: bool) -> Optional[str]:
    """Why path must not be written, or None."""
    exists = os.path.exists(path)
    if path.startswith('/dev/') or (exists and not os.path.isfile(path)):
        return f'refusing device path {path}'
    if exists and not force:
        return f'{path} exists (use --force)'
    return None


def read_file(path: str) -> bytes:
    with open(path, 'rb') as f:
        return f.read()


def read_extras(items: List[str]) -> FileList:
    """SRC:FATPATH arguments to (FATPATH, data) pairs."""
    out = []
    for item in items:
        src, _, dst = item.partition(':')
        out.append((dst, read_file(src)))
    return out


def loader_files(a: argparse.Namespace) -> FileList:
    out = []
    if a.x64:
        out.append(('EFI/BOOT/BOOTX64.EFI', read_file(a.x64)))
    if a.aa64:
        out.append(('EFI/BOOT/BOOTAA64.EFI', read_file(a.aa64)))
    return out


def startup_script(loaders: FileList) -> FileList:
    """The UEFI shell auto-runs STARTUP.NSH: a fallback for firmware
    without an automatic Boot#### entry."""
    path = loaders[0][0].replace('/', '\\')
    return [('STARTUP.NSH', f'\\{path}\r\n'.encode('ascii'))]


def build_image(a: argparse.Namespace, files: FileList) -> bytes:
    if a.superfloppy:
        return build_volume(files, a.sectors, 0)
    vol2 = None
    if a.data_mb:
        vol2 = build_volume(read_extras(a.data_extra), a.data_mb * 2048,
                            data_start(a.sectors))
    return build_disk(build_volume(files, a.sectors, PART_START), vol2)


def parse_args() -> argparse.Namespace:
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', required=True)
    ap.add_argument('--x64', default=None)
    ap.add_argument('--aa64', default=None)
    ap.add_argument('--startup-nsh', action='store_true',
                    help='add STARTUP.NSH fallback launching the default loader')
    ap.add_argument('--extra', action='append', default=[],
                    help='extra file as SRC:FATPATH (e.g. k.elf:KAM/KERNEL.ELF)')
    ap.add_argument('--sectors', type=int, default=131072,
                    help='volume size in sectors (default 131072 = 64MB)')
    ap.add_argument('--superfloppy', action='store_true',
                    help='omit the MBR, volume starts at offset 0 '
                         '(El Torito EFI boot images)')
    ap.add_argument('--data-mb', type=int, default=0,
                    help='append a second FAT16 data partition of N MB')
    ap.add_argument('--data-extra', action='append', default=[],
                    help='data partition file as SRC:FATPATH (repeatable)')
    ap.add_argument('--force', action='store_true',
                    help='overwrite an existing output file')
    return ap.parse_args()


def usage_problem(a: argparse.Namespace) -> Optional[str]:
    """Why the arguments cannot give an image, or None."""
    if a.superfloppy and a.data_mb:
        return '--data-mb needs partitions'
    if not (a.x64 or a.aa64 or a.extra):
        return 'no EFI files to add'
    return output_problem(a.out, a.force)


def main() -> int:
    a = parse_args()
    problem = usage_problem(a)
    if problem:
        print(f'mkesp: {problem}', file=sys.stderr)
        return 1
    loaders = loader_files(a)
    files = loaders + read_extras(a.extra)
    if a.startup_nsh and loaders:
        files += startup_script(loaders)
    img = build_image(a, files)
    os.makedirs(os.path.dirname(a.out) or '.', exist_ok=True)
    with open(a.out, 'wb') as f:
        f.write(img)
    print(f'mkesp: {a.out} ({len(img)//1024//1024}MB, {len(files)} files)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
