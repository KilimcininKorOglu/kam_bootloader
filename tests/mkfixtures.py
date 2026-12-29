#!/usr/bin/env python3
"""mkfixtures.py: make the disk images in tests/images with a real Linux.

The host tests read these images. macOS and a plain container cannot write
such file systems, so a Debian in QEMU does it, on disks that are files. Run
this only for a new image or a change of fixture_tree.py.

IMAGE is debian-13-genericcloud-amd64.raw, it is never changed. PACKAGES has
the .deb files that it lacks: xfsprogs, btrfs-progs, lvm2, cryptsetup-bin and
what they depend on.
Usage: mkfixtures.py --image IMAGE --packages DIR --e2fsprogs DIR [NAME...]
"""
import argparse
import json
import lzma
import os
import shutil
import sys
import tempfile
from typing import Dict, List, Tuple

import test_install

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'images')
UUID = '5c26993a-ac30-424a-9c4b-faec4434d234'
PER_JOB = 6

# mkfs.xfs makes nothing below 300MB, except for the tests of XFS itself.
XFS = ('TEST_DIR=/mnt TEST_DEV=$D QA_CHECK_FS=true '
       f'mkfs.xfs -q -f -L "my label" -m uuid={UUID}')
FILL = ('mount $D /mnt\npython3 /run/job/packages/fixture_tree.py /mnt {}\n'
        'umount /mnt\n')

# Two physical volumes with 64KB for the text of the group. It changes until
# the text goes over the end of that ring and on at its start.
LVM = '''
modprobe -a dm-raid dm-thin-pool || true
printf 'label: dos\\n,48M,8e\\n,,8e\\n' | sfdisk -q $D
udevadm settle
pvcreate -qq -y --metadatasize 64k --dataalignment 64k ${D}1 ${D}2
vgcreate -qq -s 1M vg0 ${D}1 ${D}2
lvcreate -qq -y -n first -L 12M vg0 ${D}1
lvcreate -qq -y -n between -L 4M vg0 ${D}1
lvextend -qq -L +8M vg0/first ${D}1
lvcreate -qq -y -n a.b-c_d+e -i 2 -I 64k -L 16M vg0
lvcreate -qq -y -n mirror --type raid1 -m 1 -L 4M vg0
lvcreate -qq -y -n spread -L 4M vg0 ${D}1
lvextend -qq -L +6M vg0/spread ${D}2
n=1
for lv in first between a.b-c_d+e mirror spread; do
    mkfs.ext4 -q -b 1024 -U 0000000$n-ac30-424a-9c4b-faec4434d234 /dev/vg0/$lv
    mount /dev/vg0/$lv /mnt
    python3 /run/job/packages/fixture_tree.py /mnt lv
    umount /mnt
    n=$((n + 1))
done
wraps() { python3 /run/job/packages/fixture_tree.py ${D}1 wraps; }
i=0
until sync && blockdev --flushbufs ${D}1 && wraps; do
    vgchange -qq --addtag round$i vg0
    i=$((i + 1))
    [ $i -lt 400 ]
done
vgchange -qq -an vg0
'''

# A group on the whole disk, whose volume is in two pieces.
LVM_ONE = '''
pvcreate -qq -y $D
vgcreate -qq -s 1M {0} $D
lvcreate -qq -y -n system -L {1}M {0}
lvcreate -qq -y -n other -L 4M {0}
lvextend -qq -l +100%FREE {0}/system
mkfs.ext4 -q -U ''' + UUID + ''' /dev/{0}/system
'''

# mkfs writes the UUID, and the kernel packs the files: every one, also when
# that saves little.
BTRFS = f'mkfs.btrfs -q -f -L "my label" -U {UUID}'
PACK = ('mount -o compress-force={} $D /mnt\n'
        'python3 /run/job/packages/fixture_tree.py /mnt packed\n'
        'sync\numount /mnt\n')

# Subvolumes as distributions have them. "system" is in @, which holds one
# more. The default one is a snapshot below @snapshots.
BTRFS_SUBVOLS = BTRFS + ''' $D
mount $D /mnt
btrfs subvolume create /mnt/@ > /dev/null
btrfs subvolume create /mnt/@home > /dev/null
btrfs subvolume create /mnt/@snapshots > /dev/null
btrfs subvolume create /mnt/@/inner > /dev/null
python3 /run/job/packages/fixture_tree.py /mnt/@ system
echo inner > /mnt/@/inner/file
mkdir -p /mnt/@snapshots/1
btrfs subvolume snapshot /mnt/@ /mnt/@snapshots/1/snapshot > /dev/null
echo snapshot > /mnt/@snapshots/1/snapshot/boot/one
btrfs subvolume set-default /mnt/@snapshots/1/snapshot
# A part of a file that shares the data of another one, not from its start.
python3 /run/job/packages/fixture_tree.py /mnt packed
xfs_io -c 'reflink /mnt/text 409600 0 204800' -f /mnt/shared > /dev/null
umount /mnt
'''

# Four partitions as the disks of one volume. The guest has all images at the
# same time, and Linux wants a UUID for each volume then.
BTRFS_DISKS = '''
printf 'label: gpt\\n,130M\\n,130M\\n,130M\\n,130M\\n' | sfdisk -q $D
udevadm settle
mkfs.btrfs -q -f -U 0000000{3}-ac30-424a-9c4b-faec4434d234 -d {0} -m {1} \\
    ${{D}}1 ${{D}}2 ${{D}}3 ${{D}}4
udevadm settle
btrfs device scan > /dev/null
mount -o compress-force={2} ${{D}}1 /mnt
python3 /run/job/packages/fixture_tree.py /mnt {4}
umount /mnt
'''

# A Linux system in the subvolume @ with a boot entry, and a place for one.
BTRFS_BOOT = BTRFS + ''' $D
mount $D /mnt
btrfs subvolume create /mnt/@ > /dev/null
python3 /run/job/packages/fixture_tree.py /mnt/@ boot
mkdir -p /mnt/@/boot/loader/entries
printf '%s\\n' 'title KAM in a subvolume' 'version 6.12.1' \\
    'linux /@/boot/vmlinuz-6.12.1' 'initrd /@/initrd.img' \\
    'options kam-test console=ttyS0' > /mnt/@/boot/loader/entries/kam.conf
umount /mnt
'''
# The files of a system in stripes over two disks.
BTRFS_TWO = '''
printf 'label: gpt\\n,130M\\n,130M\\n' | sfdisk -q $D
udevadm settle
mkfs.btrfs -q -f -U 00000005-ac30-424a-9c4b-faec4434d234 -d raid0 -m raid1 \\
    ${D}1 ${D}2
udevadm settle
btrfs device scan > /dev/null
mount ${D}1 /mnt
python3 /run/job/packages/fixture_tree.py /mnt boot
umount /mnt
'''
BTRFS_EMPTY = BTRFS + ''' $D
mount $D /mnt
btrfs subvolume create /mnt/@ > /dev/null
btrfs subvolume create /mnt/@boot > /dev/null
umount /mnt
'''

# Encrypted disks. The volume key is known, so a boot test can put its files
# in (cryptimg.c), and the derivation of the keys costs next to nothing. The
# passphrases are those of test_fs.py.
CRYPT = '''
modprobe dm-crypt
K=/run/keys-kam
mkdir -p $K
python3 -c 'import hashlib, sys
sys.stdout.buffer.write(hashlib.sha512(b"KAM volume key").digest())' > $K/64
head -c 32 $K/64 > $K/32
printf 'first pass' > $K/a
printf '\\305\\237ifre two' > $K/b
printf 'the third one' > $K/c
FAST='--pbkdf-force-iterations 1000'
ARGON='--pbkdf-force-iterations 4 --pbkdf-memory 32'
'''
CRYPT_FILL = '''
cryptsetup open --key-file $K/a $D kamcrypt
mkfs.ext4 -q -b 1024 -O ^has_journal -U {0} /dev/mapper/kamcrypt
mount /dev/mapper/kamcrypt /mnt
python3 /run/job/packages/fixture_tree.py /mnt {1}
umount /mnt
cryptsetup close kamcrypt
'''
LUKS2 = ('''cryptsetup -q luksFormat --type luks2 --label 'my disk' \\
    --luks2-metadata-size 16k --luks2-keyslots-size 1024k \\
    -c aes-xts-plain64 --uuid 0000000{0}-c0de-424a-9c4b-faec4434d234 \\
    -s {1} --volume-key-file $K/{2} {3} --key-file $K/a $D
''')
LUKS1 = '''cryptsetup -q luksFormat --type luks1 -c aes-xts-plain64 $FAST \\
    --uuid 0000000{0}-c0de-424a-9c4b-faec4434d234 \\
    -s {1} --volume-key-file $K/{2} --hash {3} --key-file $K/a $D
'''
# A passphrase for each way to derive a key.
CRYPT_KDFS = CRYPT + LUKS2.format(
    1, 512, 64, '--pbkdf argon2i --pbkdf-parallel 1 $ARGON') + '''
cryptsetup -q luksAddKey --key-file $K/a --pbkdf argon2id \\
    --pbkdf-parallel 4 $ARGON $D $K/b
cryptsetup -q luksAddKey --key-file $K/a --pbkdf pbkdf2 --hash sha512 \\
    $FAST $D $K/c
''' + CRYPT_FILL.format(UUID, 'tiny')
# A group on an encrypted disk with sectors of 4KB.
CRYPT_LVM = CRYPT + LUKS2.format(
    2, 256, 32, '--pbkdf pbkdf2 --hash sha256 $FAST --sector-size 4096') + '''
cryptsetup open --key-file $K/a $D kamcrypt
pvcreate -qq -y /dev/mapper/kamcrypt
vgcreate -qq -s 1M vgcrypt /dev/mapper/kamcrypt
lvcreate -qq -y -n system -L 8M vgcrypt
mkfs.ext4 -q -O ^has_journal -U ''' + UUID + ''' /dev/vgcrypt/system
mount /dev/vgcrypt/system /mnt
python3 /run/job/packages/fixture_tree.py /mnt tiny
umount /mnt
vgchange -qq -an vgcrypt
cryptsetup close kamcrypt
'''
CRYPT_OLD = CRYPT + LUKS1.format(3, 256, 32, 'sha1') + CRYPT_FILL.format(
    UUID, 'tiny')
# The first slot is empty.
CRYPT_OLD512 = CRYPT + LUKS1.format(4, 512, 64, 'sha512') + CRYPT_FILL.format(
    UUID, 'tiny') + '''
cryptsetup -q luksAddKey --key-file $K/a $FAST $D $K/b
cryptsetup -q luksKillSlot --key-file $K/b $D 0
'''
CRYPT_BOOT = CRYPT + LUKS2.format(
    5, 512, 64, '--pbkdf argon2id --pbkdf-parallel 1 $ARGON'
) + CRYPT_FILL.format(UUID, 'boot')

# The file systems of Windows. The driver of the kernel writes them, for the
# compressed file it is the one of ntfs-3g.
NTFS = ('mkntfs -q -Q -F -L "my label" {} $D\n'
        'ntfslabel --new-serial=5C26993AAC30424A $D\n')
NTFS_FILL = FILL.replace('mount $D', 'mount -t ntfs3 $D')
NTFS_PACKED = '''
ntfs-3g $D /mnt
mkdir /mnt/packed
setfattr -n system.ntfs_attrib_be -v 0x00000800 /mnt/packed
python3 -c 'open("/mnt/packed/text", "w").write("kernel option " * 9000)'
umount /mnt
'''
EXFAT = 'mkfs.exfat -q -L "my label" {} $D\ntune.exfat -I 0x1234ABCD $D\n'

# Name: size in MB, tree, and the commands that make the disk $D.
IMAGES: Dict[str, Tuple[int, str]] = {
    'xfs-v5': (64, XFS + ' $D\n' + FILL.format('full')),
    'xfs-1k': (64, XFS + ' -b size=1024 $D\n' + FILL.format('full')),
    'xfs-dir64k': (64, XFS + ' -n size=65536 $D\n' + FILL.format('full')),
    'xfs-v4': (64, XFS + ',crc=0 -n ftype=0 $D\n' + FILL.format('full')),
    'xfs-v4-512': (64, XFS + ',crc=0 -b size=512 $D\n' + FILL.format('full')),
    'xfs-small': (32, XFS + ' -b size=1024 $D\n' + FILL.format('small')),
    'xfs-small4': (32, XFS + ',crc=0 $D\n' + FILL.format('small')),
    'xfs-empty': (160, XFS + ' $D\n'),
    'xfs-boot': (32, XFS + ' $D\n' + FILL.format('boot')),
    'btrfs': (256, BTRFS + ' $D\n' + FILL.format('full')),
    'btrfs-holes': (256, BTRFS + ' -O ^no-holes -n 4096 $D\n' +
                    FILL.format('full')),
    'btrfs-mixed': (128, BTRFS + ' -M -n 4096 $D\n' + FILL.format('small')),
    'btrfs-zlib': (128, BTRFS + ' -n 32768 $D\n' + PACK.format('zlib')),
    'btrfs-lzo': (128, BTRFS + ' -n 65536 $D\n' + PACK.format('lzo')),
    'btrfs-zstd': (128, BTRFS + ' --csum sha256 $D\n' + PACK.format('zstd')),
    'btrfs-subvols': (128, BTRFS_SUBVOLS),
    'btrfs-raid0': (528, BTRFS_DISKS.format('raid0', 'raid1', 'zstd', 1,
                                            'packed')),
    'btrfs-raid10': (528, BTRFS_DISKS.format('raid10', 'raid10', 'none', 2,
                                             'lv')),
    'btrfs-raid1c3': (528, BTRFS_DISKS.format('raid1c3', 'raid1c3', 'lzo', 3,
                                              'lv')),
    'btrfs-raid5': (528, BTRFS_DISKS.format('raid5', 'raid1', 'none', 4,
                                            'lv')),
    'btrfs-boot': (128, BTRFS_BOOT),
    'btrfs-two': (264, BTRFS_TWO),
    'btrfs-empty': (400, BTRFS_EMPTY),
    'lvm': (96, LVM),
    'ntfs': (128, NTFS.format('') + NTFS_FILL.format('win') + NTFS_PACKED),
    'ntfs-512': (128, NTFS.format('-c 512') + NTFS_FILL.format('win')),
    'ntfs-64k': (160, NTFS.format('-c 65536') + NTFS_FILL.format('win')),
    'ntfs-small': (16, NTFS.format('') + NTFS_FILL.format('winsmall')),
    'ntfs-host': (24, NTFS.format('') + NTFS_FILL.format('host')),
    'exfat': (192, EXFAT.format('') + FILL.format('win')),
    'exfat-small': (16, EXFAT.format('-c 512') + FILL.format('winsmall')),
    'lvm-boot': (32, LVM_ONE.format('vgboot', 10) +
                 FILL.format('boot').replace('$D', '/dev/vgboot/system') +
                 'vgchange -qq -an vgboot\n'),
    'luks2': (12, CRYPT_KDFS),
    'luks2-lvm': (16, CRYPT_LVM),
    'luks1': (12, CRYPT_OLD),
    'luks1-512': (12, CRYPT_OLD512),
    'luks2-boot': (16, CRYPT_BOOT),
    'luks-empty': (200, CRYPT + LUKS2.format(
        6, 512, 64, '--pbkdf argon2id --pbkdf-parallel 1 $ARGON') + '''
cryptsetup open --key-file $K/a $D kamcrypt
mkfs.ext4 -q -O ^has_journal -U ''' + UUID + ''' /dev/mapper/kamcrypt
cryptsetup close kamcrypt
'''),
    'lvm-empty': (200, LVM_ONE.format('vgempty', 60) +
                  'vgchange -qq -an vgempty\n'),
}


def key_areas(disk: bytes) -> Tuple[int, int, List[Tuple[int, int]]]:
    """The part of an encrypted disk with the keys, and the key slots in it
    that are in use, as places and lengths."""
    def number(at: int, size: int = 4) -> int:
        return int.from_bytes(disk[at:at + size], 'big')

    if number(6, 2) == 1:
        slots = [208 + i * 48 for i in range(8)]
        return 4096, number(104) * 512, [
            (number(at + 40) * 512, number(108) * 4000) for at in slots
            if number(at) == 0x00AC71F3]
    text = json.loads(disk[4096:number(8, 8)].split(b'\0')[0])
    areas = [slot['area'] for slot in text['keyslots'].values()]
    return (2 * number(8, 8), int(text['segments']['0']['offset']),
            [(int(x['offset']), int(x['size'])) for x in areas])


def drop_noise(disk: bytes) -> bytes:
    """cryptsetup writes random bytes over the key slots that nobody uses.
    Zeros say the same, and do not fill the repository."""
    if disk[:6] != b'LUKS\xba\xbe':
        return disk
    start, end, used = key_areas(disk)
    out = bytearray(disk)
    out[start:end] = bytes(end - start)
    for at, size in used:
        out[at:at + size] = disk[at:at + size]
    return bytes(out)


def make(a: argparse.Namespace, work: str, names: List[str]) -> None:
    """One start of the guest. The disks come behind its own and the job."""
    m = test_install.Machine(a, work, names[0])
    script = 'dpkg -i /run/job/packages/*.deb > /dev/null\n'
    for i, name in enumerate(names):
        size, commands = IMAGES[name]
        disk = m.path(name)
        with open(disk, 'wb') as f:
            f.truncate(size << 20)
        m.more.append(('raw', disk))
        script += f'D=/dev/vd{chr(ord("c") + i)}\n{commands}'
    m.job('make', script + 'sync\n', direct=True)
    for name in names:
        with open(m.path(name), 'rb') as f:
            packed = lzma.compress(drop_noise(f.read()),
                                   preset=9 | lzma.PRESET_EXTREME)
        with open(os.path.join(OUT, name + '.img.xz'), 'wb') as f:
            f.write(packed)
        print(f'{name}: {len(packed)} bytes')


def main() -> int:
    ap = argparse.ArgumentParser()
    for option in ('image', 'packages', 'e2fsprogs'):
        ap.add_argument('--' + option, required=True)
    ap.add_argument('name', nargs='*')
    a = ap.parse_args()
    names = a.name or list(IMAGES)
    os.makedirs(OUT, exist_ok=True)
    a.kam = os.path.join(HERE, 'fixture_tree.py')  # goes to the guest too
    work = tempfile.mkdtemp(prefix='kam-fixtures-')
    try:
        test_install.prepare(a, work)
        for i in range(0, len(names), PER_JOB):
            make(a, work, names[i:i + PER_JOB])
    except test_install.Failed as e:
        print(f'FAIL: {e}\nthe logs are in {work}')
        return 1
    shutil.rmtree(work)
    return 0


if __name__ == '__main__':
    sys.exit(main())
