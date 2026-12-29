#!/usr/bin/env python3
"""test_install.py: install KAM into a real Debian or Ubuntu in QEMU, start the
system with it, take it away again and start it with its own boot loader.

IMAGE is a raw cloud image for amd64 (debian-13-genericcloud or
ubuntu-26.04-server-cloudimg), it is never changed. PACKAGES is a directory
with the .deb files that the image lacks. Debian: efibootmgr, libefiboot1t64,
libefivar1t64, sbsigntool, and lvm2, btrfs-progs and cryptsetup-bin with what
they depend on.
Ubuntu: none.
Usage: test_install.py --image IMAGE --packages DIR --build build
           --kam KAM.deb --firmware CODE.fd --vars VARS.fd
           --e2fsprogs DIR [CASE...]
Cases: mbr (needs /boot on the root partition) bios xfs lvm btrfs luks
luksuefi uefi refuse secboot (needs build/shim). They run side by side.
"""
import argparse
import lzma
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import uuid
from concurrent.futures import ThreadPoolExecutor
from typing import Callable, Dict, List, Sequence, Tuple

# Seconds for one step of a guest, also on a computer with other work.
LIMIT = 900
HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.join(HERE, '..', 'tools')
sys.path.insert(0, TOOLS)
from expect_boot import keys_of, send, wait_for  # noqa: E402
SECTOR = 512
ROOT_TYPE = uuid.UUID('4f68bce3-e8cd-4db1-96e7-fbcaf984b709')  # x86-64
BOOT_TYPE = uuid.UUID('bc13c2ff-59e6-4262-a352-b275fd6f7172')  # /boot
OPTIONS = 'ro console=ttyS0 cloud-init=disabled'

# "! command" does not stop a script that runs with set -e.
# "area" is what an installation on BIOS may write to: everything before the
# first partition, and the BIOS boot partition.
HELPERS = r'''
fails() { if "$@"; then echo "must fail: $*"; exit 1; fi; }
area() {
    dd if=/dev/vda bs=512 count=2048
    if [ -b /dev/vda14 ]; then cat /dev/vda14; fi
}
'''

MOUNT_ESP = 'mountpoint -q /boot/efi || mount /boot/efi\n'

# The first job of every case. The service runs job.sh of a volume with the
# label KAMJOB at each later start that has one.
SETUP = r'''
mount -o remount,rw /
''' + MOUNT_ESP + r'''dpkg -i /run/job/packages/*.deb
[ ! -e /boot/loader/entries ]
systemctl mask -q ssh ssh.socket e2scrub_reap unattended-upgrades
cat > /usr/local/sbin/kam-job <<'END'
#!/bin/sh
udevadm settle
[ -e /dev/disk/by-label/KAMJOB ] || exit 0
mkdir -p /run/job
mount LABEL=KAMJOB /run/job
{
    echo JOB-START
    PATH=/usr/sbin:/usr/bin:/sbin:/bin sh -eux /run/job/job.sh
    echo "JOB-EXIT $?"
} > /run/job.log 2>&1
# The login on the serial port cuts off everybody who had it open.
cat /run/job.log > /dev/ttyS0
sync
sleep 1
systemctl poweroff -f
END
chmod +x /usr/local/sbin/kam-job
printf '%s\n' '[Unit]' 'After=local-fs.target' '[Service]' 'Type=oneshot' \
    'ExecStart=/usr/local/sbin/kam-job' '[Install]' \
    'WantedBy=multi-user.target' > /etc/systemd/system/kam-job.service
systemctl enable -q kam-job.service
sed -i 's/ ro / ro cloud-init=disabled /' /boot/grub/grub.cfg
area > /root/start
'''

# The menu follows the kernels: one comes, one goes.
HOOKS = r'''
cp "/boot/vmlinuz-$(uname -r)" /boot/vmlinuz-6.99.0-test
echo x > /boot/initrd.img-6.99.0-test
/etc/initramfs/post-update.d/zz-kam 6.99.0-test
grep -Eqx 'initrd (/boot|/@boot)?/initrd.img-6.99.0-test' \
    /boot/loader/entries/kam-6.99.0-test.conf
rm /boot/vmlinuz-6.99.0-test /boot/initrd.img-6.99.0-test
/etc/kernel/postrm.d/zz-kam 6.99.0-test
[ ! -e /boot/loader/entries/kam-6.99.0-test.conf ]
[ "$(ls /boot/loader/entries | wc -l)" = 1 ]
'''

# GRUB adds BOOT_IMAGE= to the options, so without it KAM started the kernel.
BY_KAM = r'''fails grep BOOT_IMAGE= /proc/cmdline
state=/boot/efi/KAM/STATE
[ -e $state ] || state=/boot/KAM/STATE
[ "$(wc -c < $state)" = 512 ]
[ "$(head -c 8 $state)" = KAMSTATE ]
# KAM remembers the kernel that it started, not the recovery entry.
[ "$(dd if=$state bs=1 skip=16 count=16 | tr -d "\\0" | wc -c)" -gt 8 ]
[ "$(dd if=$state bs=1 skip=32 count=16 | tr -d "\\0" | wc -c)" = 0 ]
'''
BY_HAND = BY_KAM + 'kam-install uninstall\n'
BY_PACKAGE = BY_KAM + r'''
dpkg -r kam-bootloader
[ ! -e /usr/lib/kam ]
dpkg -i /run/job/packages/kam-bootloader_*.deb
'''
UNINSTALL = r'''
kam-install status | grep 'not installed'
area > /root/now
cmp /root/now /root/start
[ ! -e /boot/loader ]
[ ! -e /boot/efi/EFI/KAM ]
[ ! -e /boot/KAM/STATE ]
[ ! -e /boot/efi/KAM/STATE ]
[ ! -e /boot/efi/KAM/BOOT.LOG ]
[ -s /etc/kernel/cmdline ]
'''
NO_ENTRY = 'efibootmgr > /root/efi\nfails grep KAM /root/efi\n'

# Outside of the boot code only empty sectors change on BIOS.
BIOS = r'''
kam-install install
kam-install install
kam-install status | grep 'KAM starts from /dev/vda'
area > /root/now
cmp -i 440 -n 72 /root/now /root/start
cmp -l /root/now /root/start > /root/diff || true
[ -s /root/diff ]
awk '$1 > 440 && $3 != 0 { bad = 1 } END { exit bad }' /root/diff
# By hand, from a rescue system: the saved boot code gives the old sector.
dd if=/var/lib/kam/mbr.before of=/root/now bs=440 count=1 conv=notrunc
cmp -n 512 /root/now /root/start
''' + HOOKS

# An MBR disk, the usual one of a BIOS computer. Its disk signature is zero,
# which some tools leave there: the disk has no ID then.
GRUB_ON_MBR = r'''
grub-install --target=i386-pc /dev/vda
rm /etc/default/grub.d/10_cloud.cfg
update-grub
sed -i 's/ ro / ro cloud-init=disabled /' /boot/grub/grub.cfg
sync
area > /root/start
'''
# Another boot loader takes the first sector and the place of stage2. A new
# installation must save that loader and may not wipe what is not KAM.
TAKEN_OVER = r'''
kam-install install
at=$(sed -n 's/^stage2=//p' /var/lib/kam/state)
count=$(sed -n 's/^stage2_count=//p' /var/lib/kam/state)
dd if=/root/start of=/dev/vda bs=440 count=1 conv=notrunc
yes other | dd of=/dev/vda bs=512 seek=$at count=4 iflag=fullblock conv=notrunc
kam-install status | grep 'another boot loader'
kam-install install
dd if=/dev/vda bs=512 skip=$at count=4 of=/root/other
yes other | head -c 2048 | cmp - /root/other
cmp -n 440 /var/lib/kam/mbr.before /root/start
dd if=/dev/zero of=/dev/vda bs=512 seek=$at count=$count conv=notrunc
# Something emptied the place of KAM: a new installation takes it again. The
# first round goes to the place in front, the second one stays there.
for round in 1 2; do
    at=$(sed -n 's/^stage2=//p' /var/lib/kam/state)
    dd if=/dev/zero of=/dev/vda bs=512 seek=$at count=$count conv=notrunc
    kam-install install
    now=$(sed -n 's/^stage2=//p' /var/lib/kam/state)
    dd if=/dev/vda bs=512 skip=$now count=$count of=/root/other
    cmp -n "$(stat -c %s /usr/lib/kam/stage2.bin)" /root/other \
        /var/lib/kam/stage2.kam
done
[ $now = $at ]
# KAM is there, but the boot sector from before is lost: nothing to go back to.
mv /var/lib/kam/mbr.before /root/
area > /root/disk1
fails kam-install install
area > /root/disk2
cmp /root/disk1 /root/disk2
[ ! -e /var/lib/kam/mbr.before ]
mv /root/mbr.before /var/lib/kam/
'''

# /boot moves to a volume of the second disk. Ubuntu has a line for its own
# /boot partition, which would win.
MOVE_BOOT = r'''
udevadm settle
mount -o ${OPT:=defaults} $BOOT /mnt
cp -a /boot/vmlinuz-* /boot/initrd.img-* /boot/config-* /boot/grub /mnt/
umount /mnt
sed -i '\#[[:space:]]/boot[[:space:]]#d' /etc/fstab
echo "UUID=$(blkid -s UUID -o value $BOOT) /boot auto $OPT 0 2" \
    >> /etc/fstab
'''
ON_XFS = r'''
[ "$(findmnt -n -o FSTYPE /boot)" = xfs ]
kam-install install > /root/out
cat /root/out
grep 'KAM cannot remember the last entry' /root/out
kam-install status | grep 'KAM starts from /dev/vdc'
[ -s /boot/KAM/KAM.INI ]
[ ! -e /boot/KAM/STATE ]
'''
# /boot is in the subvolume @boot. A snapshot in there is a place where KAM does
# not look, until it is the default subvolume.
ON_BTRFS = r'''
[ "$(findmnt -n -o SOURCE /boot)" = '/dev/vdc1[/@boot]' ]
btrfs subvolume snapshot /boot /boot/deep
umount -R /boot
mount -o subvol=@boot/deep /dev/vdc1 /boot
fails kam-install install > /root/out 2>&1
cat /root/out
grep 'in those at the top only' /root/out
[ ! -e /boot/KAM ]
[ ! -e /boot/loader ]
[ ! -e /var/lib/kam ]
btrfs subvolume set-default /boot
kam-install install
grep -x "linux /@boot/deep/vmlinuz-$(uname -r)" /boot/loader/entries/kam-*.conf
kam-install uninstall
umount /boot
mount /boot
mount /boot/efi
btrfs subvolume set-default 5 /boot
btrfs subvolume delete /boot/deep
kam-install install > /root/out
cat /root/out
grep 'KAM cannot remember the last entry' /root/out
kam-install status | grep 'KAM starts from /dev/vdc'
[ -s /boot/KAM/KAM.INI ]
[ ! -e /boot/KAM/STATE ]
'''
# The volume of that group has two pieces and a file for the last entry. KAM
# cannot read a snapshot, but the volume that has one.
ON_LVM = r'''
[ "$(findmnt -n -o SOURCE /boot)" = /dev/mapper/vgempty-system ]
vgreduce --removemissing vgempty
lvremove -y vgempty/other
lvcreate -y -s -n before -L 4M vgempty/system
mount -o ro /dev/vgempty/before /boot
fails kam-install install > /root/out 2>&1
cat /root/out
grep 'linear and striped logical volumes only' /root/out
umount /boot
[ ! -e /boot/KAM ]
kam-install install
kam-install status | grep 'KAM starts from /dev/vdc'
[ -s /boot/KAM/STATE ]
'''
# The system opens the disk of /boot with a key file, before it mounts it.
OPEN_LUKS = r'''
printf 'first pass' > /root/luks.key
chmod 600 /root/luks.key
printf '%s\n' '[Unit]' 'DefaultDependencies=no' 'After=systemd-udevd.service' \
    '[Service]' 'Type=oneshot' 'RemainAfterExit=yes' \
    'ExecStart=/bin/sh -c "udevadm settle; cryptsetup open --key-file \
/root/luks.key UUID=00000006-c0de-424a-9c4b-faec4434d234 kamboot; \
udevadm settle"' > /etc/systemd/system/kam-open.service
systemctl daemon-reload
systemctl start kam-open.service
BOOT=/dev/mapper/kamboot
OPT=defaults,x-systemd.requires=kam-open.service
'''
# A logical volume in the encrypted disk instead of a file system.
LVM_IN_LUKS = r'''
wipefs -q -a $BOOT
pvcreate -y $BOOT
vgcreate vgcrypt $BOOT
lvcreate -y -W n -n boot -L 150M vgcrypt
mkfs.ext4 -q /dev/vgcrypt/boot
BOOT=/dev/vgcrypt/boot
'''
# A cipher or a hash that KAM does not know is refused before the first write.
ON_LUKS = r'''
[ "$(findmnt -n -o SOURCE /boot)" = /dev/mapper/kamboot ]
mkdir /root/bin
cat > /root/bin/cryptsetup <<'END'
#!/bin/sh
/usr/sbin/cryptsetup "$@" | sed "$(cat /root/edit)"
END
chmod +x /root/bin/cryptsetup
for edit in 's/aes-xts-plain64/serpent-xts-plain64/' 's/sha256/whirlpool/'; do
    echo "$edit" > /root/edit
    fails env PATH=/root/bin:$PATH kam-install install > /root/out 2>&1
    cat /root/out
    grep 'which KAM cannot open' /root/out
    [ ! -e /boot/KAM ]
    [ ! -e /boot/loader ]
    [ ! -e /var/lib/kam ]
done
'''
BIOS_LUKS = r'''
printf 'XKBLAYOUT="tr"\nXKBVARIANT=""\n' > /etc/default/keyboard
kam-install install > /root/out
cat /root/out
grep 'with the keyboard layout trq' /root/out
[ "$(head -n 1 /boot/KAM/KAM.INI)" = 'keyboard trq' ]
grep 'because /boot is encrypted' /root/out
kam-install status | grep 'KAM starts from /dev/vdc'
[ -s /boot/KAM/KAM.INI ]
[ ! -e /boot/KAM/STATE ]
'''
UEFI_LUKS = r'''
# LAYOUT VARIANT LINE: what Linux has, and what KAM.INI gets from it.
keyboard() {
    rm -rf /boot/efi/KAM
    printf 'XKBMODEL="pc105"\nXKBLAYOUT="%s"\nXKBVARIANT="%s"\n' "$1" "$2" \
        > /etc/default/keyboard
    kam-install install > /root/out
    [ "$(sed -n /keyboard/p /boot/efi/KAM/KAM.INI)" = "$3" ]
}
keyboard us '' 'keyboard us'
keyboard tr f 'keyboard trf'
keyboard gb '' 'keyboard uk'
keyboard fr,us latin9, 'keyboard fr'
keyboard de nodeadkeys 'keyboard de-nodeadkeys'
keyboard es '' 'keyboard es'
keyboard us dvorak ''
grep 'does not know the keyboard layout us-dvorak' /root/out
rm /etc/default/keyboard
printf 'KEYMAP=de-latin1\n' > /etc/vconsole.conf
rm -rf /boot/efi/KAM
kam-install install
[ "$(sed -n /keyboard/p /boot/efi/KAM/KAM.INI)" = 'keyboard de' ]
printf 'XKBLAYOUT=tr\n' > /etc/default/keyboard
kam-install update
[ "$(sed -n /keyboard/p /boot/efi/KAM/KAM.INI)" = 'keyboard de' ]
rm -rf /boot/efi/KAM
mkdir -p /boot/efi/KAM
printf 'timeout 5\n' > /boot/efi/KAM/KAM.INI
printf 'the log of KAM 0.4\n' > /boot/efi/KAM/BOOT.LOG
kam-install install
[ "$(wc -c < /boot/efi/KAM/BOOT.LOG)" = 8192 ]
fails grep 0.4 /boot/efi/KAM/BOOT.LOG
kam-install install
[ "$(grep -c unlock /boot/efi/KAM/KAM.INI)" = 1 ]
[ "$(sed -n /keyboard/p /boot/efi/KAM/KAM.INI)" = 'keyboard trq' ]
[ "$(head -n 1 /boot/efi/KAM/KAM.INI)" = \
    'unlock 00000006-c0de-424a-9c4b-faec4434d234' ]
[ -s /boot/efi/KAM/STATE ]
[ ! -e /boot/KAM ]
'''
OFF_SECOND = r'''
fails grep BOOT_IMAGE= /proc/cmdline
kam-install status | grep 'KAM starts from /dev/vda'
kam-install uninstall
kam-install status | grep 'not installed'
cmp -n 440 /dev/vda /dev/zero
[ ! -e /boot/loader ]
'''

UEFI = r'''
kam-install install
kam-install install
kam-install status | grep 'KAM is the first boot entry'
[ "$(efibootmgr | grep -c 'KAM')" = 1 ]
cmp /boot/efi/EFI/KAM/grubx64.efi /usr/lib/kam/BOOTX64.EFI
''' + HOOKS

# Disks that KAM cannot be installed on. Each one takes the place of /boot:
# the first partition too near to the start, GPT without a BIOS boot
# partition, a gap that something uses, no partition table, and a file system
# that KAM cannot read. Nothing may be written.
REFUSE = r'''
echo "root=/dev/vda1 ro" > /etc/kernel/cmdline
refused() { # DISK VOLUME SECTORS MESSAGE
    dd if="$1" bs=512 count="$3" of=/root/disk1
    mount "$2" /boot
    fails kam-install install --bios > /root/out 2>&1
    cat /root/out
    grep "$4" /root/out
    [ ! -e /boot/loader ]
    [ ! -e /boot/KAM ]
    [ ! -e /var/lib/kam ]
    umount /boot
    dd if="$1" bs=512 count="$3" of=/root/disk2
    cmp /root/disk1 /root/disk2
}
refused /dev/vdc /dev/vdc1 63 'no room for KAM'
refused /dev/vdd /dev/vdd2 4096 'has no BIOS boot partition'
refused /dev/vde /dev/vde1 2048 'no room for KAM'
refused /dev/vdf /dev/vdf 2 'partitions, LVM and LUKS only'
mount -t tmpfs none /boot
fails kam-install install --bios > /root/out 2>&1
grep 'which KAM cannot read' /root/out
[ -z "$(ls -A /boot)" ]
umount /boot
fails setpriv --reuid=65534 kam-install install
fails kam-install uninstall
fails kam-install install --uefi
kam-install entries
kam-install update
[ ! -e /boot/loader ]
[ ! -e /var/lib/kam ]
'''

KEY_ASKED = r'''
mokutil --sb-state | grep enabled
: > /root/empty
fails kam-install install --mok-hash /root/empty
[ ! -e /var/lib/kam ]
order=$(efibootmgr | grep BootOrder)
mokutil --generate-hash=kamtest > /root/hash
# A system without a shim gets the one of the package.
mkdir /root/away
for f in /boot/efi/EFI/*/shimx64.efi /usr/lib/shim/shimx64.efi.signed*; do
    if [ -e "$f" ]; then mkdir -p "/root/away${f%/*}"; mv "$f" "/root/away$f"; fi
done
kam-install install --mok-hash /root/hash
cmp /boot/efi/EFI/KAM/shimx64.efi /usr/lib/kam/shim/shimx64.efi
cmp /boot/efi/EFI/KAM/mmx64.efi /usr/lib/kam/shim/mmx64.efi
kam-install uninstall
[ -z "$(mokutil --list-new)" ]
cp -r /root/away/* /
kam-install install --mok-hash /root/hash
kam-install status | grep waiting
[ "$(efibootmgr | grep BootOrder)" = "$order" ]
[ "$(stat -c %a /var/lib/kam/kam.key)" = 600 ]
[ "$(stat -c %a /var/lib/kam)" = 700 ]
'''
# Nobody pressed a key in the ten seconds that MokManager waits.
KEY_MISSED = r'''
grep BOOT_IMAGE= /proc/cmdline
kam-install status | grep waiting
kam-install uninstall
[ -z "$(mokutil --list-new)" ]
kam-install install --mok-hash /root/hash
'''
MISSED = ['Press any key', '', 'GRUB', '', 'login:']
KEY_KNOWN = r'''
# The key is known now, so no request waits that an uninstall could take back.
kam-install uninstall
kam-install status | grep 'not installed'
kam-install install
dpkg -i /run/job/packages/kam-bootloader_*.deb
kam-install status | grep 'KAM is the first boot entry'
kam-install update
echo "GRUBS=$(ls /boot/efi/EFI/*/grubx64.efi | grep -vc EFI/KAM)"
'''
CONFIRM = ['Press any key', r'\r', 'Enroll MOK', r'\d\r', 'Continue', r'\d\r',
           'Enroll the key(s)?', r'\d\r', 'Password', r'kamtest\r', 'Reboot',
           r'\r', 'GRUB', '', 'login:']
# On BIOS a serial line counts as a keyboard: with the Turkish layout the key
# of ' is the one with i.
ASKED_TRQ = ['Keyboard: Turkish Q', r"f'rst pass\r", 'disk: open', '']
ASKED = ['Passphrase for my disk', r'first pass\r', 'disk: open', '']
WITH_KAM = ['Booting 1 in', '', 'login:']
WITH_GRUB = ['GRUB', '', 'login:']
# The last item of the menu, then its first entry.
RECOVERY = ['Booting 1 in', r'\u\r', 'Recovery', r'\r']


class Failed(Exception):
    pass


def run(cmd: List[str]) -> str:
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    out = p.stdout.decode('utf-8', 'replace')
    if p.returncode:
        raise Failed(f'{cmd[0]}: {out[-1500:]}')
    return out


def partition(image: str, kind: uuid.UUID) -> Tuple[int, int, str]:
    """First sector, number of sectors and ID, or zeros when none is there."""
    with open(image, 'rb') as f:
        f.seek(SECTOR + 72)
        f.seek(struct.unpack('<Q', f.read(8))[0] * SECTOR)
        table = f.read(128 * 128)
    for at in range(0, len(table), 128):
        if table[at:at + 16] == kind.bytes_le:
            first, last = struct.unpack_from('<QQ', table, at + 32)
            return (first, last - first + 1,
                    str(uuid.UUID(bytes_le=table[at + 16:at + 32])))
    return 0, 0, ''


def mbr_disk(path: str, data: bytes, start: int, fill: int) -> None:
    """A disk with one partition. fill goes into every byte of the gap."""
    entry = struct.pack('<B3sB3sII', 0, b'\xff' * 3, 0x83, b'\xff' * 3, start,
                        len(data) // SECTOR)
    with open(path, 'wb') as f:
        f.write(bytes(440) + b'KAMT\0\0' + entry + bytes(48) + b'\x55\xaa' +
                bytes([fill]) * ((start - 1) * SECTOR) + data)


def gpt_disk(path: str, data: bytes) -> None:
    """The layout of a GPT disk from mkusb.py, but no partition for BIOS."""
    sys.path.insert(0, TOOLS)
    import mkusb  # pylint: disable=import-outside-toplevel
    mkusb.TYPE_BIOS_BOOT = '0FC63DAF-8483-4772-8E79-3D69D8477DE4'
    with open(path, 'wb') as f:
        f.write(mkusb.build_gpt(bytes(510) + b'\x55\xaa', bytes(SECTOR), data))


class Machine:
    """A machine whose disk starts as the image, with the ways to start it."""

    def __init__(self, a: argparse.Namespace, work: str, name: str) -> None:
        self.a = a
        self.work = work
        self.dir = os.path.join(work, name)
        os.mkdir(self.dir)
        self.disk = self.path('disk.qcow2')
        run(['qemu-img', 'create', '-q', '-f', 'qcow2', '-F', 'raw', '-b',
             os.path.abspath(a.image), self.disk])
        self.format = 'qcow2'
        self.root = f'PARTUUID={a.root}'
        self.firmware: List[str] = []
        self.more: List[Tuple[str, str]] = []  # format and path

    def path(self, name: str) -> str:
        return os.path.join(self.dir, name)

    def use_uefi(self, code: str, variables: str, secure: bool) -> None:
        own = self.path('vars.fd')
        shutil.copyfile(variables, own)
        self.firmware = ['-machine', 'q35,smm=on' if secure else 'q35']
        if secure:
            self.firmware += ['-global',
                              'driver=cfi.pflash01,property=secure,value=on']
        self.firmware += [
            '-drive', f'if=pflash,format=raw,unit=0,readonly=on,file={code}',
            '-drive', f'if=pflash,format=raw,unit=1,file={own}']

    def command(self, extra: List[str]) -> List[str]:
        return (['qemu-system-x86_64', '-m', '1024', '-smp', '2',
                 '-nographic', '-net', 'none'] + self.firmware +
                ['-drive', f'if=virtio,format={self.format},file={self.disk}']
                + extra)

    def drives(self) -> List[str]:
        return [arg for kind, path in self.more for arg in
                ('-drive', f'if=virtio,format={kind},file={path}')]

    def boot(self, name: str, steps: List[str]) -> None:
        run([sys.executable, os.path.join(TOOLS, 'expect_boot.py'),
             self.path(name + '.log'), str(LIMIT)] + steps + ['--'] +
            self.command(self.drives()))

    def job(self, name: str, script: str, direct: bool = False,
            asked: Sequence[str] = ()) -> None:
        """Run a script as root in the system. It must end with 0. direct
        starts the kernel without the boot loader of the disk. asked: the
        questions of KAM on the way, each with its answer."""
        tree = self.path(name)
        os.mkdir(tree)
        with open(os.path.join(tree, 'job.sh'), 'w', encoding='ascii') as f:
            f.write(HELPERS + script)
        packages = os.path.join(tree, 'packages')
        shutil.copytree(self.a.packages, packages)
        shutil.copy(self.a.kam, packages)
        volume = self.make_ext4(name + '.img', tree, '32M', 'KAMJOB')
        extra = ['-no-reboot', '-drive', f'if=virtio,format=raw,file={volume}']
        extra += self.drives()
        self.wait(name, self.command(
            extra + (self.direct_boot() if direct else [])), asked)

    def make_ext4(self, name: str, tree: str, size: str, label: str) -> str:
        volume = self.path(name)
        run([os.path.join(self.a.e2fsprogs, 'mke2fs'), '-q', '-F', '-t',
             'ext4', '-L', label, '-d', tree, volume, size])
        return volume

    def direct_boot(self) -> List[str]:
        shell = ('mkdir -p /run/job; mount LABEL=KAMJOB /run/job; '
                 'echo JOB-START; sh -eu /run/job/job.sh; '
                 'echo JOB-EXIT $$?; sync')
        return ['-kernel', os.path.join(self.work, 'vmlinuz'),
                '-initrd', os.path.join(self.work, 'initrd'), '-append',
                f'root={self.root} {OPTIONS} '
                'systemd.unit=kernel-command-line.service '
                'systemd.run_success_action=poweroff-force '
                f'systemd.run="/bin/sh -c \'{shell}\'"']

    @staticmethod
    def answer(proc: 'subprocess.Popen[bytes]', log: str,
               asked: Sequence[str]) -> None:
        at = 0
        for text, keys in zip(asked[0::2], asked[1::2]):
            at = wait_for(proc, log, text.encode(), at, time.time() + LIMIT)
            if at < 0:
                raise Failed(f'no "{text}" in {log}')
            send(proc, keys_of(keys), log)

    def wait(self, name: str, command: List[str],
             asked: Sequence[str]) -> None:
        log = self.path(name + '.log')
        with open(log, 'wb') as out:
            with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=out,
                                  stderr=subprocess.STDOUT) as proc:
                try:
                    self.answer(proc, log, asked)
                    if proc.wait(LIMIT):
                        raise Failed(f'QEMU failed, see {log}')
                finally:
                    proc.kill()
        with open(log, 'rb') as f:
            text = f.read().replace(b'\0', b'').decode('utf-8', 'replace')
        if not re.search(r'JOB-EXIT 0\b', text):
            job = text.partition('JOB-START')[2].partition('JOB-EXIT')[0]
            raise Failed(f'job {name} in {log}:\n{job[-3000:]}')


def options_line(m: Machine) -> str:
    return f"echo 'root={m.root} {OPTIONS}' > /etc/kernel/cmdline\n"


def cycle(m: Machine, install: str, uninstall: str) -> None:
    m.job('setup', SETUP, direct=True)
    m.job('install', options_line(m) + install)
    m.boot('kam', WITH_KAM)
    m.boot('recovery', RECOVERY + [m.a.rescue])
    m.job('uninstall', uninstall)
    m.boot('grub', WITH_GRUB)


def case_bios(m: Machine) -> None:
    cycle(m, BIOS, BY_HAND + UNINSTALL)


def case_uefi(m: Machine) -> None:
    m.use_uefi(m.a.firmware, m.a.vars, False)
    cycle(m, UEFI, BY_PACKAGE + UNINSTALL + NO_ENTRY)


def case_refuse(m: Machine) -> None:
    tree = m.path('tree')
    os.mkdir(tree)
    for name in ('vmlinuz-1', 'initrd.img-1'):
        with open(os.path.join(tree, name), 'w', encoding='ascii') as f:
            f.write('x')
    volume = m.make_ext4('boot.ext4', tree, '8M', 'other-boot')
    with open(volume, 'rb') as f:
        data = f.read()
    disks = [m.path(n) for n in ('near.img', 'gpt.img', 'full.img')]
    mbr_disk(disks[0], data, 63, 0)
    gpt_disk(disks[1], data)
    mbr_disk(disks[2], data, 2048, 0xAA)
    m.job('setup', SETUP, direct=True)
    m.more = [('raw', d) for d in disks + [volume]]
    m.job('refuse', REFUSE)


def check_menu(m: Machine) -> None:
    """KAM lists the shim and the GRUBs of the system, not its own files."""
    with open(m.path('known.log'), 'rb') as f:
        grubs = re.findall(rb'(?m)^GRUBS=(\d+)', f.read())
    with open(m.path('kam.log'), 'rb') as f:
        menu = f.read().lower()
    found = [menu.count(name + b' [efi]') for name in
             (b'shimx64.efi', b'grubx64.efi', b'mmx64.efi')]
    if not grubs or found != [1, int(grubs[0]), 0]:
        raise Failed(f'shim, GRUB and MokManager in the menu: {found}, '
                     f'GRUBs on the disk: {grubs}')


def case_secboot(m: Machine) -> None:
    shim = os.path.join(m.a.build, 'shim')
    m.job('setup', SETUP, direct=True)
    m.use_uefi(os.path.join(shim, 'OVMF_CODE_4M.secboot.fd'),
               os.path.join(shim, 'OVMF_VARS_4M.ms.fd'), True)
    m.job('asked', options_line(m) + KEY_ASKED)
    m.boot('missed', MISSED)
    m.job('again', KEY_MISSED)
    m.boot('confirm', CONFIRM)
    m.job('known', KEY_KNOWN)
    m.boot('kam', WITH_KAM)
    check_menu(m)
    m.job('uninstall', BY_HAND + UNINSTALL + NO_ENTRY)


def case_mbr(m: Machine) -> None:
    """The root file system alone on an MBR disk."""
    volume = m.path('root.img')
    os.rename(os.path.join(m.work, 'root.img'), volume)
    fstab = m.path('fstab')
    with open(fstab, 'w', encoding='ascii') as f:
        f.write(f'UUID={m.a.root_uuid} / ext4 rw,errors=remount-ro 0 1\n')
    debugfs = os.path.join(m.a.e2fsprogs, 'debugfs')
    run([debugfs, '-w', '-R', 'rm /etc/fstab', volume])
    run([debugfs, '-w', '-R', f'write {fstab} /etc/fstab', volume])
    m.disk = m.path('disk.img')
    size = os.path.getsize(volume)
    entry = struct.pack('<B3sB3sII', 0x80, b'\xff' * 3, 0x83, b'\xff' * 3,
                        2048, size // SECTOR)
    with open(m.disk, 'wb') as f:
        f.write(bytes(446) + entry + bytes(48) + b'\x55\xaa')
    run(['dd', f'if={volume}', f'of={m.disk}', 'bs=1048576', 'seek=1',
         'conv=notrunc'])
    os.remove(volume)
    m.format = 'raw'
    m.root = f'UUID={m.a.root_uuid}'
    m.job('setup', SETUP.replace(MOUNT_ESP, '') + GRUB_ON_MBR, direct=True)
    m.job('install', options_line(m) + TAKEN_OVER + HOOKS)
    m.boot('kam', WITH_KAM)
    m.job('uninstall', BY_HAND + UNINSTALL)
    m.boot('grub', WITH_GRUB)


def boot_disk(m: Machine, image: str) -> str:
    """A second disk with this volume in its first partition."""
    with lzma.open(os.path.join(HERE, 'images', image)) as f:
        volume = f.read()
    disk = m.path('boot.img')
    mbr_disk(disk, volume, 2048, 0)
    m.more = [('raw', disk)]
    return disk


def second_disk(m: Machine, image: str, setup: str, install: str,
                after: str, asked: Sequence[str] = ()) -> None:
    """BIOS with /boot on a second disk. The computer starts from that disk as
    soon as KAM is on it."""
    disk = boot_disk(m, image)
    m.job('setup', SETUP + setup + MOVE_BOOT, direct=True)
    m.job('install', options_line(m) + install + HOOKS)
    m.more = [(m.format, m.disk)]
    m.disk, m.format = disk, 'raw'
    m.boot('kam', [*asked, *WITH_KAM])
    # The machine lost its power there. /boot was not unmounted.
    m.job('uninstall', after + OFF_SECOND, asked=asked)


def case_xfs(m: Machine) -> None:
    second_disk(m, 'xfs-empty.img.xz', 'BOOT=/dev/vdc1\n', ON_XFS, '')


def case_btrfs(m: Machine) -> None:
    second_disk(m, 'btrfs-empty.img.xz', 'BOOT=/dev/vdc1\nOPT=subvol=@boot\n',
                ON_BTRFS, '')


def case_lvm(m: Machine) -> None:
    second_disk(m, 'lvm-empty.img.xz',
                'vgchange -ay vgempty\nBOOT=/dev/vgempty/system\n', ON_LVM,
                BY_KAM)


def case_luks(m: Machine) -> None:
    second_disk(m, 'luks-empty.img.xz', OPEN_LUKS, ON_LUKS + BIOS_LUKS, '',
                ASKED_TRQ)


def luks_uefi(m: Machine, setup: str, check: str) -> None:
    boot_disk(m, 'luks-empty.img.xz')
    m.use_uefi(m.a.firmware, m.a.vars, False)
    m.job('setup', SETUP + OPEN_LUKS + setup + MOVE_BOOT, direct=True)
    m.job('install', options_line(m) + check + UEFI_LUKS + HOOKS)
    m.boot('kam', ASKED + WITH_KAM)
    m.job('uninstall', BY_HAND + UNINSTALL + NO_ENTRY, asked=ASKED)
    m.boot('grub', WITH_GRUB)


def case_luksuefi(m: Machine) -> None:
    luks_uefi(m, '', ON_LUKS)


def case_lukslvm(m: Machine) -> None:
    luks_uefi(m, LVM_IN_LUKS, '[ "$(findmnt -n -o SOURCE /boot)" = '
              '/dev/mapper/vgcrypt-boot ]\n')


CASES: Dict[str, Callable[[Machine], None]] = {
    'mbr': case_mbr, 'bios': case_bios, 'xfs': case_xfs, 'lvm': case_lvm,
    'btrfs': case_btrfs, 'luks': case_luks, 'luksuefi': case_luksuefi,
    'lukslvm': case_lukslvm, 'uefi': case_uefi, 'refuse': case_refuse,
    'secboot': case_secboot}


def parse_args() -> argparse.Namespace:
    ap = argparse.ArgumentParser()
    for name in ('image', 'packages', 'build', 'kam', 'firmware', 'vars',
                 'e2fsprogs'):
        ap.add_argument('--' + name, required=True)
    ap.add_argument('case', nargs='*')
    a = ap.parse_args()
    a.case = a.case or [n for n in CASES if n != 'mbr' or
                        not partition(a.image, BOOT_TYPE)[1]]
    unknown = set(a.case) - set(CASES)
    if unknown:
        ap.error(f'unknown case: {", ".join(sorted(unknown))}')
    return a


def copy_volume(image: str, kind: uuid.UUID, path: str) -> str:
    """Copy the partition of this type to path and return its ID."""
    first, count, name = partition(image, kind)
    if count:
        run(['dd', f'if={image}', f'of={path}', 'bs=512', f'skip={first}',
             f'count={count}'])
    return name


def prepare(a: argparse.Namespace, work: str) -> None:
    """The kernel of the image, for starts without a boot loader."""
    root, boot = (os.path.join(work, n) for n in ('root.img', 'boot.img'))
    a.root = copy_volume(a.image, ROOT_TYPE, root)
    if not a.root:
        raise Failed('the image has no x86-64 root partition')
    own_boot = copy_volume(a.image, BOOT_TYPE, boot)
    volume, where = (boot, '') if own_boot else (root, '/boot')
    debugfs = os.path.join(a.e2fsprogs, 'debugfs')
    names = run([debugfs, '-R', f'ls -p {where}/', volume])
    for kind, out in (('vmlinuz', 'vmlinuz'), ('initrd.img', 'initrd')):
        hit = re.search(rf'/({re.escape(kind)}-[^/]+)/', names)
        if not hit:
            raise Failed(f'the image has no {kind} in /boot')
        run([debugfs, '-R', f'dump {where}/{hit.group(1)} '
             f'{os.path.join(work, out)}', volume])
    head = run([os.path.join(a.e2fsprogs, 'dumpe2fs'), '-h', root])
    a.root_uuid = re.findall(r'Filesystem UUID:\s+(\S+)', head)[0]
    # Ubuntu has a menu for it. Debian asks for the password of root, which the
    # image does not have.
    units = run([debugfs, '-R', 'ls -p /usr/lib/systemd/system/', root])
    a.rescue = ('Recovery Menu' if '/friendly-recovery.service/' in units else
                'root account is locked')
    if own_boot:
        os.remove(boot)


def run_case(a: argparse.Namespace, work: str, name: str) -> bool:
    try:
        CASES[name](Machine(a, work, name))
    except (Failed, OSError, subprocess.SubprocessError) as e:
        print(f'FAIL install {name}: {e}', flush=True)
        return False
    print(f'ok   install {name}', flush=True)
    return True


def main() -> int:
    a = parse_args()
    work = tempfile.mkdtemp(prefix='kam-install-')
    try:
        prepare(a, work)
        with ThreadPoolExecutor(max_workers=4) as pool:
            good = list(pool.map(lambda n: run_case(a, work, n), a.case))
    except Failed as e:
        print(f'FAIL install: {e}')
        good = [False]
    if all(good):
        shutil.rmtree(work)
        return 0
    print(f'the logs are in {work}')
    return 1


if __name__ == '__main__':
    sys.exit(main())
