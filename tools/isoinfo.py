#!/usr/bin/env python3
"""isoinfo.py: host-side ISO9660 inspector. Lists the volume label, walks
the directory tree, and hashes file contents. No dependencies.
Usage: isoinfo.py IMAGE [--sha256]
"""
import argparse
import hashlib
import sys
from typing import Iterator, NamedTuple

SECTOR = 2048
RECORD_MIN = 34  # 33 fixed bytes + a one-byte name (ECMA-119 9.1)


class Record(NamedTuple):
    extent: int
    size: int
    is_dir: bool
    name: bytes


def le32(v: bytes, o: int) -> int:
    return int.from_bytes(v[o:o + 4], "little")


def records(d: bytes, lba: int, size: int) -> Iterator[Record]:
    """Records of one directory, without the '.' and '..' records."""
    off = 0
    while off < size:
        r = d[lba * SECTOR + off:][:255]
        if not r:
            raise ValueError(f"directory at sector {lba} leaves the image")
        if r[0] == 0:  # padding up to the next sector
            off = (off // SECTOR + 1) * SECTOR
            continue
        if r[0] < RECORD_MIN or 33 + r[32] > r[0]:
            raise ValueError(f"bad directory record at sector {lba}+{off}")
        name = r[33:33 + r[32]]
        if name not in (b"\x00", b"\x01"):
            yield Record(le32(r, 2), le32(r, 10), bool(r[25] & 2), name)
        off += r[0]


def list_files(d: bytes, lba: int, size: int, prefix: str,
               sha256: bool) -> int:
    count = 0
    for rec in records(d, lba, size):
        name = prefix + rec.name.decode("latin1").split(";")[0]
        if rec.is_dir:
            count += list_files(d, rec.extent, rec.size, name + "/", sha256)
            continue
        line = f"{name} lba={rec.extent} size={rec.size}"
        if sha256:
            start = rec.extent * SECTOR
            digest = hashlib.sha256(d[start:start + rec.size]).hexdigest()
            line += f" sha256={digest}"
        print(line)
        count += 1
    return count


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("--sha256", action="store_true")
    a = ap.parse_args()
    with open(a.image, "rb") as f:
        d = f.read()

    pvd = d[16 * SECTOR:17 * SECTOR]
    if pvd[0:6] != b"\x01CD001":
        print("isoinfo: no primary volume descriptor", file=sys.stderr)
        return 1
    print(f"label: {pvd[40:72].decode('latin1').rstrip()}")
    print(f"sectors: {le32(pvd, 80)}")
    try:
        nfiles = list_files(d, le32(pvd, 156 + 2), le32(pvd, 156 + 10), "",
                            a.sha256)
    except ValueError as e:
        print(f"isoinfo: {e}", file=sys.stderr)
        return 1
    print(f"files: {nfiles}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
