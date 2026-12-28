#!/usr/bin/env python3
"""mkpkg.py: put the installer and the programs of KAM into packages.

  kam-bootloader_VERSION_all.deb  for Debian and Ubuntu
  kam-bootloader-VERSION.tar.gz   for other systems, and the source of the rpm

Both hold the same files, among them the shim of Debian (build/shim, see
secboot.mk) for systems with Secure Boot that have none. Installing a package does not change how the
computer starts, that is what kam-install does. The same input gives the same
bytes: every time in the files is 0.
Usage: mkpkg.py --version 0.5 --build build --out DIR
"""
import argparse
import gzip
import io
import os
import re
import sys
import tarfile
from typing import Dict, List, NamedTuple, Tuple

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, '..')
NAME = 'kam-bootloader'
HOOKS = ('etc/kernel/postinst.d/zz-kam', 'etc/kernel/postrm.d/zz-kam',
         'etc/initramfs/post-update.d/zz-kam')

CONTROL = """\
Package: {name}
Version: {version}
Architecture: all
Maintainer: KilimcininKorOglu <229108989+KilimcininKorOglu@users.noreply.github.com>
Installed-Size: {size}
Depends: util-linux (>= 2.36), coreutils
Recommends: efibootmgr, mokutil, sbsigntool, openssl
Suggests: shim-signed
Section: admin
Priority: optional
Homepage: https://github.com/KilimcininKorOglu/kam_bootloader
Description: small boot loader for UEFI and BIOS
 KAM starts Linux kernels, EFI programs and ISO files from a menu. After the
 installation of this package run "kam-install install" to make it the boot
 loader of this computer, and "kam-install uninstall" to go back.
"""

# A new version of the package brings new programs for the ESP or the disk.
POSTINST = """\
#!/bin/sh
set -e
if [ "$1" = configure ] && [ -n "$2" ]; then
    kam-install update ||
        echo "W: KAM on the disk is still the version from before" >&2
fi
"""

# Without this package nothing keeps the menu up to date, so the boot loader
# from before takes over again.
PRERM = """\
#!/bin/sh
set -e
if [ "$1" = remove ] && [ -f /var/lib/kam/state ]; then
    kam-install uninstall
fi
"""


LICENSES = 'THIRD_PARTY_LICENSES.txt'  # from licenses.py


class Item(NamedTuple):
    path: str
    mode: int
    data: bytes
    link: str = ''


def read_file(*parts: str) -> bytes:
    with open(os.path.join(*parts), 'rb') as f:
        return f.read()


def payload(build: str) -> List[Item]:
    items = [Item('usr/lib/kam/' + n, 0o644, read_file(build, n))
             for n in ('mbr.bin', 'stage2.bin', 'BOOTX64.EFI',
                       'BOOTAA64.EFI')]
    items.append(Item('usr/lib/kam/kam-install', 0o755,
                      read_file(ROOT, 'install', 'kam-install')))
    items.append(Item('usr/sbin/kam-install', 0o777, b'',
                      '../lib/kam/kam-install'))
    items += [Item(f'usr/lib/kam/shim/{n}.efi', 0o644,
                   read_file(build, 'shim', n + '.efi.signed'))
              for n in ('shimx64', 'mmx64', 'shimaa64', 'mmaa64')]
    items.append(Item(f'usr/share/doc/{NAME}/{LICENSES}', 0o644,
                      read_file(build, LICENSES)))
    hook = read_file(ROOT, 'install', 'kernel-hook')
    items += [Item(h, 0o755, hook) for h in HOOKS]
    items.append(Item(f'usr/share/doc/{NAME}/copyright', 0o644,
                      read_file(ROOT, 'LICENSE')))
    return sorted(items)


def directories(items: List[Item]) -> List[str]:
    found: Dict[str, None] = {}
    for item in items:
        parts = item.path.split('/')[:-1]
        for n in range(1, len(parts) + 1):
            found['/'.join(parts[:n])] = None
    return sorted(found)


def tar_gz(items: List[Item], prefix: str, dirs: bool) -> bytes:
    raw = io.BytesIO()
    with tarfile.open(fileobj=raw, mode='w', format=tarfile.GNU_FORMAT) as t:
        for name in directories(items) if dirs else []:
            info = tarfile.TarInfo(prefix + name)
            info.type, info.mode = tarfile.DIRTYPE, 0o755
            info.uname = info.gname = 'root'
            t.addfile(info)
        for item in items:
            info = tarfile.TarInfo(prefix + item.path)
            info.mode, info.size = item.mode, len(item.data)
            info.uname = info.gname = 'root'
            if item.link:
                info.type, info.linkname = tarfile.SYMTYPE, item.link
            t.addfile(info, io.BytesIO(item.data))
    return gzip.compress(raw.getvalue(), mtime=0)


def ar_archive(members: List[Tuple[str, bytes]]) -> bytes:
    out = b'!<arch>\n'
    for name, data in members:
        out += (f'{name:<16}{0:<12}{0:<6}{0:<6}{"100644":<8}'
                f'{len(data):<10}`\n').encode('ascii')
        out += data + b'\n' * (len(data) % 2)
    return out


def make_deb(items: List[Item], version: str) -> bytes:
    size = sum(len(i.data) for i in items) // 1024 + 1
    control = CONTROL.format(name=NAME, version=version, size=size)
    conffiles = ''.join(f'/{h}\n' for h in HOOKS)
    meta = [Item('control', 0o644, control.encode('ascii')),
            Item('conffiles', 0o644, conffiles.encode('ascii')),
            Item('postinst', 0o755, POSTINST.encode('ascii')),
            Item('prerm', 0o755, PRERM.encode('ascii'))]
    return ar_archive([('debian-binary', b'2.0\n'),
                       ('control.tar.gz', tar_gz(meta, './', False)),
                       ('data.tar.gz', tar_gz(items, './', True))])


def main() -> int:
    ap = argparse.ArgumentParser()
    for name in ('version', 'build', 'out'):
        ap.add_argument('--' + name, required=True)
    a = ap.parse_args()
    if not re.fullmatch(r'\d[0-9A-Za-z.~+]*', a.version):
        print(f'mkpkg: {a.version} is no version number', file=sys.stderr)
        return 1
    items = payload(a.build)
    # No directories in the archive: tar would put them in the place of a
    # link such as /usr/sbin.
    files = {f'{NAME}_{a.version}_all.deb': make_deb(items, a.version),
             f'{NAME}-{a.version}.tar.gz': tar_gz(items, '', False)}
    os.makedirs(a.out, exist_ok=True)
    for name, data in files.items():
        with open(os.path.join(a.out, name), 'wb') as f:
            f.write(data)
        print(f'mkpkg: {os.path.join(a.out, name)} ({len(data)} bytes)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
