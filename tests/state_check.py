#!/usr/bin/env python3
"""state_check.py: compare a drive before and after a start with KAM.
Usage: state_check.py BEFORE AFTER COUNT [E2FSCK]
COUNT sectors must differ, and each must hold the file STATE before and
after. With E2FSCK, that program must find no fault in the second partition.
       state_check.py --crash IMAGE
Mark the ext volume in the second partition as one that lost its power: its
journal has to be replayed (needs_recovery).
"""
import struct
import subprocess
import sys
import tempfile
from typing import List

SECTOR = 512
MAGIC = b"KAMSTATE"


def read(path: str) -> bytes:
    with open(path, "rb") as f:
        return f.read()


def changed(a: bytes, b: bytes) -> List[int]:
    if len(a) != len(b):
        sys.exit("FAIL: the drive changed its size")
    return [i for i in range(0, len(a), SECTOR)
            if a[i:i + SECTOR] != b[i:i + SECTOR]]


def check_ext(disk: bytes, e2fsck: str) -> None:
    start, count = struct.unpack_from("<II", disk, 446 + 16 + 8)
    with tempfile.NamedTemporaryFile() as f:
        f.write(disk[start * SECTOR:(start + count) * SECTOR])
        f.flush()
        r = subprocess.run([e2fsck, "-fn", f.name], capture_output=True,
                           text=True, check=False)
    if r.returncode != 0:
        sys.exit(f"FAIL: e2fsck\n{r.stdout}{r.stderr}")


def crash(path: str) -> None:
    with open(path, "r+b") as f:
        f.seek(446 + 16 + 8)
        incompat = struct.unpack("<I", f.read(4))[0] * SECTOR + 1024 + 0x60
        f.seek(incompat)
        flags = struct.unpack("<I", f.read(4))[0]
        f.seek(incompat)
        f.write(struct.pack("<I", flags | 4))


def main() -> None:
    if sys.argv[1] == "--crash":
        crash(sys.argv[2])
        return
    before, after = read(sys.argv[1]), read(sys.argv[2])
    places = changed(before, after)
    if len(places) != int(sys.argv[3]):
        sys.exit(f"FAIL: {len(places)} sectors changed: {places[:8]}")
    for at in places:
        if not (before.startswith(MAGIC, at) and after.startswith(MAGIC, at)):
            sys.exit(f"FAIL: the sector at byte {at} is not that of STATE")
    if len(sys.argv) > 4:
        check_ext(after, sys.argv[4])
    print(f"state_check: OK, sectors at {places}")


if __name__ == "__main__":
    main()
