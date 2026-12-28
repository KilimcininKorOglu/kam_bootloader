#!/usr/bin/env python3
"""fetchdeb.py: take files out of a pinned Ubuntu package. The package comes
from Launchpad, which keeps every published version, and must have the
given SHA-256: otherwise nothing is written.
Usage: fetchdeb.py --deb NAME.deb --sha256 HEX --out DIR PATH_IN_PACKAGE...
"""
import argparse
import hashlib
import os
import subprocess
import sys
import tempfile
import urllib.request

BASE = "https://launchpad.net/ubuntu/+archive/primary/+files/"
AR_MAGIC = b"!<arch>\n"
AR_HEADER = 60


def download(name: str, sha256: str) -> bytes:
    with urllib.request.urlopen(BASE + name, timeout=120) as r:
        data = r.read()
    got = hashlib.sha256(data).hexdigest()
    if got != sha256:
        raise ValueError(f"{name}: SHA-256 is {got}, expected {sha256}")
    return data


def data_member(deb: bytes) -> bytes:
    """The data.tar.* member of the ar archive that a .deb is."""
    if not deb.startswith(AR_MAGIC):
        raise ValueError("not a Debian package")
    at = len(AR_MAGIC)
    while at + AR_HEADER <= len(deb):
        name = deb[at:at + 16].decode("ascii").strip().rstrip("/")
        size = int(deb[at + 48:at + 58])
        at += AR_HEADER
        if name.startswith("data.tar"):
            return deb[at:at + size]
        at += size + size % 2
    raise ValueError("the package has no data archive")


def write_file(path: str, data: bytes) -> None:
    """Replace path in one step."""
    with open(path + ".tmp", "wb") as f:
        f.write(data)
        f.flush()
        os.fsync(f.fileno())
    os.replace(path + ".tmp", path)


def extract(archive: bytes, members: 'list[str]', out: str) -> None:
    # tar and not tarfile: Python reads zstd only from version 3.14 on.
    with tempfile.NamedTemporaryFile() as tmp:
        tmp.write(archive)
        tmp.flush()
        for m in members:
            r = subprocess.run(["tar", "-xOf", tmp.name, "./" + m],
                               check=True, stdout=subprocess.PIPE)
            write_file(os.path.join(out, os.path.basename(m)), r.stdout)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--deb", required=True)
    ap.add_argument("--sha256", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("members", nargs="+")
    a = ap.parse_args()
    try:
        archive = data_member(download(a.deb, a.sha256))
        os.makedirs(a.out, exist_ok=True)
        extract(archive, a.members, a.out)
    except (OSError, ValueError, subprocess.CalledProcessError) as e:
        print(f"fetchdeb: {e}", file=sys.stderr)
        return 1
    print(f"fetchdeb: {a.deb}: {len(a.members)} files in {a.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
