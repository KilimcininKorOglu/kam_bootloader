#!/usr/bin/env python3
"""log_check.py: check KAM/BOOT.LOG in a FAT16 image of mkesp.py.
Usage: log_check.py IMAGE [BEFORE]
The file must have its fixed size, and no deleted record of it may be in the
directory. With BEFORE, an image from before a start, its size and its
clusters must be the same in both: then the start allocated nothing.
"""
import struct
import sys
from typing import List, Tuple

SECTOR = 512
LOG_SIZE = 8192  # KAM_LOG_SIZE in include/kam/bootlog.h
RECORD = 32
END_OF_CHAIN = 0xFFF8


class Volume:
    """The first FAT16 volume of a disk image."""

    def __init__(self, path: str) -> None:
        with open(path, "rb") as f:
            disk = f.read()
        self.d = disk[struct.unpack_from("<I", disk, 446 + 8)[0] * SECTOR:]
        reserved, copies = struct.unpack_from("<HB", self.d, 14)
        slots = struct.unpack_from("<H", self.d, 17)[0]
        fat_bytes = struct.unpack_from("<H", self.d, 22)[0] * SECTOR
        self.cluster = self.d[13] * SECTOR
        self.fats = [reserved * SECTOR + i * fat_bytes for i in range(copies)]
        self.root = self.fats[-1] + fat_bytes
        self.data = self.root + slots * RECORD

    def chain(self, first: int, fat: int) -> List[int]:
        found = []
        while 2 <= first < END_OF_CHAIN and first not in found:
            found.append(first)
            first = struct.unpack_from("<H", self.d, fat + first * 2)[0]
        return found

    def records(self, start: int, size: int) -> List[bytes]:
        table = self.d[start:start + size]
        return [table[i:i + RECORD] for i in range(0, size, RECORD)]

    def kam_directory(self) -> List[bytes]:
        for r in self.records(self.root, self.data - self.root):
            if r[:11] == b"KAM        ":
                first = struct.unpack_from("<H", r, 26)[0]
                return [x for c in self.chain(first, self.fats[0])
                        for x in self.records(
                            self.data + (c - 2) * self.cluster, self.cluster)]
        sys.exit("FAIL: no directory KAM")


def log_place(path: str) -> Tuple[int, List[List[int]]]:
    """Size of the log, and its clusters in each copy of the FAT."""
    v = Volume(path)
    logs = [r for r in v.kam_directory() if r[1:11] == b"OOT    LOG"]
    if len(logs) != 1 or logs[0][:1] != b"B":
        sys.exit(f"FAIL: {len(logs)} records of BOOT.LOG in {path}, "
                 "with the deleted ones")
    first, size = struct.unpack_from("<HI", logs[0], 26)
    return size, [v.chain(first, fat) for fat in v.fats]


def main() -> None:
    now = log_place(sys.argv[1])
    if now[0] != LOG_SIZE:
        sys.exit(f"FAIL: BOOT.LOG has {now[0]} bytes")
    if len(sys.argv) > 2 and log_place(sys.argv[2]) != now:
        sys.exit("FAIL: BOOT.LOG moved")
    print(f"log_check: OK, clusters {now[1][0]}")


if __name__ == "__main__":
    main()
