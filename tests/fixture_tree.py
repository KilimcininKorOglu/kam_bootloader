#!/usr/bin/env python3
"""The files on the disk images in tests/images.

Linux writes this tree to the images (tests/mkfixtures.py), and the tests
write it to a directory of the host to know what has to be there. So the
content must be the same on every machine. It also has to pack well: the
images are in the repository.
Usage: fixture_tree.py DIRECTORY full|small|boot|lv|tiny|packed|system|live|win|winsmall|windows|host
       fixture_tree.py PARTITION wraps
"""
import os
import random
import struct
import sys
from typing import Dict, List

# Placeholders that a boot test replaces with a real file (fill_image.py).
FILLS = {'vmlinuz': 65536, 'KERNEL.ELF': 262144, 'KAM.INI': 4096,
         'loopback.cfg': 4096}


def write(root: str, name: str, data: bytes) -> None:
    path = os.path.join(root, name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f:
        f.write(data)


def write_parts(root: str, name: str, parts: Dict[int, bytes],
                size: int) -> None:
    """A sparse file: only the parts are data."""
    with open(os.path.join(root, name), 'wb') as f:
        for at, data in parts.items():
            f.seek(at)
            f.write(data)
        f.truncate(size)


def fill(name: str) -> bytes:
    """No block of it exists twice, so nothing can share or pack it away."""
    rnd = random.Random(name)
    head = b'KAM-FILL:' + name.encode() + b':'
    return head + rnd.randbytes(FILLS[name] - len(head))


def make_links(root: str) -> None:
    os.symlink('boot/vmlinuz-6.12.1', os.path.join(root, 'vmlinuz'))
    os.symlink('/boot/' + './' * 60 + 'one', os.path.join(root, 'long'))
    os.symlink('/boot/' + './' * 450 + 'one', os.path.join(root, 'longer'))
    os.symlink('../boot/../vmlinuz', os.path.join(root, 'boot/twice'))
    os.symlink('circle', os.path.join(root, 'circle'))
    os.symlink('missing', os.path.join(root, 'dead'))
    os.symlink('boot', os.path.join(root, 'dir'))


def make_many(root: str, name: str, count: int) -> None:
    """Empty files. Some go away again, which leaves gaps."""
    for i in range(count):
        write(root, f'{name}/a-rather-long-file-name-number-{i:05}.conf', b'')
        write(root, f'{name}/gone-{i}', b'')
    for i in range(count):
        os.remove(os.path.join(root, f'{name}/gone-{i}'))


def make_unwritten(root: str, name: str, size: int) -> None:
    """Blocks that belong to the file but were never written."""
    write(root, name, b'')
    with open(os.path.join(root, name), 'r+b') as f:
        if hasattr(os, 'posix_fallocate'):
            os.posix_fallocate(f.fileno(), 0, size)
        f.truncate(size)


def make_tree(root: str) -> None:
    rnd = random.Random(7)
    write(root, 'boot/vmlinuz-6.12.1', (rnd.randbytes(50001) * 6)[:300001])
    lines = b''.join(b'line %d of the initrd\n' % i for i in range(130000))
    write(root, 'boot/initrd.img-6.12.1', lines)
    write(root, 'boot/empty', b'')
    write(root, 'boot/one', b'x')
    write(root, 'boot/block', rnd.randbytes(4096))
    write(root, 'boot/\u015feker \u20ac.conf', b'title \xc3\xbc\n')
    make_many(root, 'some', 20)
    make_many(root, 'many', 1500)
    # Every second block: more extents than an inode or one node holds.
    parts = {i * 8192: bytes([i % 251 + 1]) * 4096 for i in range(1200)}
    parts[70 << 20] = b'the end'
    write_parts(root, 'boot/holes', parts, (70 << 20) + 5000)
    make_unwritten(root, 'boot/unwritten', 100000)
    make_links(root)


def make_pieces(root: str, names: List[str], count: int) -> None:
    """Files that grow in turns, so each one has many pieces."""
    for i in range(count):
        for name in names:
            with open(os.path.join(root, name), 'ab') as f:
                f.write(b'%s %05d\n' % (name.encode(), i) * 600)
                f.flush()
                os.fsync(f.fileno())


def make_win(root: str) -> None:
    """For the file systems of Windows: without links of Unix."""
    rnd = random.Random(10)
    write(root, 'boot/vmlinuz-6.12.1', (rnd.randbytes(50001) * 6)[:300001])
    write(root, 'boot/empty', b'')
    write(root, 'boot/one', b'x')
    write(root, 'boot/inside', b'a file in its record\n' * 20)
    write(root, 'boot/block', rnd.randbytes(4096))
    write(root, 'boot/\u015feker \u20ac.conf', b'title \xc3\xbc\n')
    write(root, 'boot/' + 'n' * 250 + '.conf', b'a long name\n')
    make_many(root, 'some', 20)
    make_many(root, 'many', 1500)
    parts = {i * 8192: bytes([i % 251 + 1]) * 4096 for i in range(1200)}
    parts[70 << 20] = b'the end'
    write_parts(root, 'boot/holes', parts, (70 << 20) + 5000)
    make_unwritten(root, 'boot/unwritten', 100000)
    make_pieces(root, ['boot/first', 'boot/second'], 150)


def make_winsmall(root: str) -> None:
    write(root, 'iso/a.conf', b'title A\nlinux /vmlinuz\n')
    write(root, 'vmlinuz', random.Random(11).randbytes(40000))
    write_parts(root, 'holes', {i * 8192: b'z' * 4096 for i in range(80)},
                700000)
    make_many(root, 'few', 3)
    make_many(root, 'more', 300)
    make_pieces(root, ['first', 'second'], 40)


def make_small(root: str) -> None:
    rnd = random.Random(8)
    write(root, 'loader/entries/a.conf', b'title A\nlinux /vmlinuz\n')
    write(root, 'vmlinuz', rnd.randbytes(40000))
    write_parts(root, 'holes', {i * 8192: b'z' * 4096 for i in range(80)},
                700000)
    make_many(root, 'few', 3)
    make_many(root, 'many', 60)
    make_many(root, 'more', 400)
    os.symlink('vmlinuz', os.path.join(root, 'link'))
    os.symlink('./' * 400 + 'vmlinuz', os.path.join(root, 'long'))


def make_boot(root: str) -> None:
    """A Linux system that is also the disk of KAM on a BIOS computer. The
    initrd is what the test kernel wants."""
    write(root, 'boot/vmlinuz-6.12.1', fill('vmlinuz'))
    write(root, 'boot/initrd.img-6.12.1', b'KAM-INITRD-DATA')
    write(root, 'KAM/KERNEL.ELF', fill('KERNEL.ELF'))
    write(root, 'KAM/KAM.INI', fill('KAM.INI'))
    os.symlink('boot/vmlinuz-6.12.1', os.path.join(root, 'vmlinuz'))
    os.symlink('/boot/initrd.img-6.12.1', os.path.join(root, 'initrd.img'))


def marks(name: str, size: int) -> bytes:
    """A large placeholder (fill_win.py): each block has its number, so it can
    be found in an image, and the image still packs well."""
    return b''.join(f'KAM-MARK {name} {i} '.encode().ljust(2048, b'.')
                    for i in range(size // 2048))


def make_windows(root: str) -> None:
    """The setup disc of Windows, and what its two WIM files hold: "pe" is the
    image that does not start."""
    rnd = random.Random(12)
    words = [rnd.randbytes(6).hex().encode() for _ in range(900)]
    for name in ('pe', 'setup'):
        for i in range(700):
            write(root, f'{name}/Windows/System32/driver{i:04}.sys',
                  b' '.join(rnd.choice(words) for _ in range(i % 60)))
        write(root, f'{name}/Windows/System32/wpeinit.exe', b'wpeinit')
        write(root, f'{name}/Windows/explorer.exe', b'\xe8' * 5000)
        write(root, f'{name}/Users/one.txt', b'x')
    write(root, 'setup/setup.exe', b'the setup')
    disc = os.path.join(root, 'disc')
    write(disc, 'sources/install.wim', marks('install.wim', 4 << 20))
    write(disc, 'boot/etfsboot.com', bytes(4096))
    for name in ('efisys.bin', 'efisys_noprompt.bin'):
        write(disc, 'efi/microsoft/boot/' + name, marks(name, 4 << 20))
    write(disc, 'efi/boot/bootx64.efi', b'no loader')


def make_host(root: str) -> None:
    """The partition with the ISO file of Windows."""
    write(root, 'iso/windows.iso', marks('windows.iso', 16 << 20))


def make_live(root: str) -> None:
    """The ISO of a Linux live system."""
    write(root, 'live/vmlinuz', fill('vmlinuz'))
    write(root, 'live/initrd.img', b'KAM-INITRD-DATA')
    write(root, 'live/bios.img', b'no loader'.ljust(2048))
    write(root, 'live/efi.img', b'see fill_image.py'.ljust(2048))
    write(root, 'boot/grub/loopback.cfg', fill('loopback.cfg'))


def make_lv(root: str) -> None:
    # No two sectors are the same, so a wrong order shows.
    write(root, 'vmlinuz', b''.join(b'%07d\n' % i for i in range(187500)))
    write(root, 'boot/one', b'x')


def make_tiny(root: str) -> None:
    """For encrypted volumes, which nothing can pack. No two sectors are the
    same here either."""
    write(root, 'vmlinuz', b''.join(b'%07d\n' % i for i in range(12500)))
    write(root, 'boot/one', b'x')


def make_packed(root: str) -> None:
    """Text of every size class that btrfs packs: in the item, one sector,
    more than one extent of 128KB, and data that does not pack at all."""
    rnd = random.Random(9)
    lines = [b'%06d %s\n' % (i, b'kernel option ' * (i % 5)) for i in
             range(60000)]
    write(root, 'text', b''.join(lines))
    write(root, 'inline', b'title KAM\n' * 150)
    write(root, 'sector', b''.join(lines[:100]))
    write(root, 'noise', rnd.randbytes(150000))
    # Pieces that pack well and pieces that do not, in one extent.
    write(root, 'mixed', b''.join(
        rnd.randbytes(3000) + bytes([65 + i % 26]) * 5000 for i in range(40)))
    write(root, 'zeros', bytes(300000))
    write(root, 'far', b''.join(rnd.choice(lines[:9000]) for _ in
                                range(12000)))


def make_system(root: str) -> None:
    """The root of a Linux system in a subvolume. Links that start with "/"
    mean this root, not the top of the volume."""
    write(root, 'boot/vmlinuz-6.12.1', b'kernel of the system\n' * 1000)
    write(root, 'boot/one', b'x')
    os.symlink('/boot/one', os.path.join(root, 'absolute'))
    os.symlink('boot/vmlinuz-6.12.1', os.path.join(root, 'vmlinuz'))


def wraps(device: str) -> bool:
    """The text of an LVM group goes over the end of its area."""
    with open(device, 'rb') as f:
        f.seek(4096 + 32)
        area, at, size = struct.unpack('<QQQ', f.read(24))
    return bool(at + size > area)


TREES = {'full': make_tree, 'small': make_small, 'boot': make_boot,
         'lv': make_lv, 'tiny': make_tiny, 'packed': make_packed, 'system': make_system,
         'live': make_live, 'win': make_win, 'winsmall': make_winsmall,
         'windows': make_windows, 'host': make_host}

if __name__ == '__main__':
    if sys.argv[2] == 'wraps':
        sys.exit(not wraps(sys.argv[1]))
    TREES[sys.argv[2]](sys.argv[1])
