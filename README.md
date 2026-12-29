# KAM Bootloader

An x86 + ARM64 bootloader written in C. Freestanding, no libc: one UEFI
C source builds for both x86_64 and AArch64, plus a BIOS path
(512-byte MBR + stage2 trampoline + C payload) for x86.

- UEFI: x86_64 + AArch64 from a single source.
- BIOS: x86 MBR + stage2 (16-bit real mode to 64-bit long mode).
- ARM64 is UEFI-only; there is no MBR/BIOS outside x86.

## What it boots

- ELF64 kernels through a shared prepare/commit loader (BIOS + UEFI),
  with a fixed test kernel stub proving load, params and jump.
- Third-party `.EFI` binaries via `LoadImage`/`StartImage` chainload.
- Linux kernels with an EFI stub, on x86_64 and AArch64: command line in
  `LoadOptions`, initrd through `LoadFile2` (Linux 5.7 or newer).
- 64-bit Linux kernels on BIOS, with initrd and command line, through the
  64-bit boot protocol of Linux.
- Linux live systems from an ISO file, on UEFI and BIOS, without a copy of
  the ISO in RAM. The boot options of the ISO are a menu of their own.
- The setup ISO of Windows 11 from its file (UEFI only), also without a copy
  in RAM.
- Other ISO files (UEFI only): KAM copies the image into RAM, shows it to
  the firmware as a CD drive and starts its default loader. This needs free
  RAM of the size of the ISO, and firmware with RAM disk support (UEFI 2.6).
  Some installers do not find their files on such a drive.
- Windows layout detection, GOP header art.
- Static `KAM/KAM.INI` config (labels, timeout, default, salted SHA-256
  boot password, per-entry initrd/cmdline) merged with a dynamic
  multi-volume scan (own ESP, other disks, data partitions; dedupe
  by volume and path).
- Files on ext2, ext3, ext4, XFS and btrfs partitions as well as on FAT, also
  inside of logical volumes (LVM) that are linear or striped, on UEFI and
  BIOS, symbolic links included.
- btrfs with subvolumes, files packed with zlib, lzo or zstd, and volumes on
  several disks (single, DUP, RAID 0, 1, 1C3, 1C4 and 10).
- Files on the partitions of Windows (NTFS, exFAT), on UEFI and BIOS.
- Disks encrypted with LUKS1 or LUKS2 on UEFI and BIOS: KAM asks for the
  passphrase, before the menu or when you choose the disk there.
- New kernels without a change to `KAM.INI`: the boot entries that Linux
  systems write (Boot Loader Specification) and, on UEFI, unified kernel
  images are in the menu by themselves, the newest version first.
- The same menu on UEFI and BIOS: arrow keys, scrolling, submenus, up to
  128 entries, command lines of up to 4095 characters.
- The menu marks the entry that was started last and the one before it. A
  submenu starts each Linux kernel in recovery mode.
- Colors and a logo for the menu, set in `KAM.INI`. The first row of the menu
  names the version of KAM.
- An in-memory boot log mirrored to ConOut and, on UEFI, written to
  `KAM/BOOT.LOG`. The password gate logs only outcomes, never secrets. The
  file always has 8 KB. KAM makes it once and then only writes over it, so a
  start allocates no space on the EFI partition.

## Layout

```
include/kam/   -> headers (UEFI, BIOS, ELF, ISO, config, crypto)
src/core/      -> code that UEFI and BIOS share (KAM.INI, menu, partitions,
                  file systems)
src/uefi/      -> UEFI app, both arches from one C source
src/bios/      -> MBR (512B) + 16-to-64 stage2 trampoline + core loader +
                  main program
src/kernel/    -> test kernel stub (both arches)
src/linux/     -> Linux EFI stub test fixture (both arches)
linker/        -> per-arch linker scripts
tools/         -> image builders (mkesp/mkiso/mkusb/mkpasswd),
                  inspectors (isoinfo/imgcheck/fatread),
                  QEMU drivers (drive_boot, shot_boot)
install/       -> kam-install and the hook for kernel packages (POSIX sh)
tests/         -> host unit tests (no firmware needed), installer test
.github/       -> CI workflow (full matrix on ubuntu-latest)
```

## Requirements

macOS:

```sh
brew install nasm lld llvm qemu lizard-analyzer osslsigncode e2fsprogs \
  shellcheck wimlib
```

Linux (same as CI):

```sh
sudo apt-get install -y nasm llvm clang lld \
  qemu-system-x86 qemu-system-arm ovmf qemu-efi-aarch64 pipx \
  osslsigncode xz-utils zstd e2fsprogs shellcheck wimtools
pipx install lizard
```

The Secure Boot targets download about 11 MB of pinned Debian and Ubuntu
packages.

On Linux the Makefile defaults (Homebrew paths) are overridden:

```sh
make test-all LLVM=/usr/bin \
  QEMU_X64_FW=/usr/share/OVMF/OVMF_CODE_4M.fd \
  QEMU_AA64_FW=/usr/share/AAVMF/AAVMF_CODE.fd
```

## Quick start

```sh
make test-all   # full matrix: BIOS + UEFI x64/aa64 + media + host checks
```

Interactive runs (no assertions, watch the console yourself):

```sh
make run-bios
make run-x64
make run-aa64
```

## Test matrix

`make test-all` runs everything below. QEMU tests boot real firmware
(SeaBIOS/OVMF on x64, EDK2 virt on aa64) and assert serial output;
`shot_boot` additionally screenshots the display and asserts GOP pixels.

| Target(s)                                                                                    | What is covered                                                                                                                                                                                                                  |
|----------------------------------------------------------------------------------------------|----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `test-bios`                                                                                  | MBR, stage2 long-mode entry, E820 map, ELF kernel                                                                                                                                                                                |
| `unittest`                                                                                   | Host tests: SHA-256 vectors, ELF prepare/commit, config parsing, ISO probe, plus `mkesp`/`imgcheck`/`isoinfo` image audits                                                                                                       |
| `check-msvc`                                                                                 | clang-cl compile check on x64 + aa64 sources                                                                                                                                                                                     |
| `test-x64`, `test-aa64`                                                                      | Default boot reaches the test kernel                                                                                                                                                                                             |
| `test-chain-x64`, `test-chain-aa64`                                                          | `.EFI` chainload via LoadImage/StartImage                                                                                                                                                                                        |
| `test-iso-x64`, `test-iso-aa64`                                                              | ISO9660 + El Torito probe                                                                                                                                                                                                        |
| `test-isoboot-x64`                                                                           | The loader inside an ISO starts from the RAM disk                                                                                                                                                                                |
| `test-isobig-x64`                                                                            | An ISO larger than the free RAM gets a message                                                                                                                                                                                   |
| `test-live-x64`, `test-live-aa64`, `test-livefat-x64`, `test-livefat-aa64`, `test-bios-live` | A Linux live system on an ISO file: its menu, default entry, editor and password, the ISO on ext4 and on FAT                                                                                                                     |
| `test-winiso`, `test-winiso-x64`, `test-winiso-aa64`, `test-bios-winiso`                     | The setup disc of Windows on an ISO file: the changed `boot.wim` checked with wimlib, the start from NTFS, the refusal on ext4, FAT and BIOS                                                                                     |
| `test-config-x64`, `test-config-aa64`                                                        | `KAM.INI` labels, timeout, default entry                                                                                                                                                                                         |
| `test-win-x64`                                                                               | Windows layout detection                                                                                                                                                                                                         |
| `test-linux-x64`, `test-linux-aa64`                                                          | Linux entry: command line and initrd reach the kernel                                                                                                                                                                            |
| `test-gop-x64`, `test-gop-aa64`                                                              | GOP header art, resolution line, pixel asserts                                                                                                                                                                                   |
| `test-cd-bios`, `test-cd-efi`                                                                | El Torito CD boot, BIOS and UEFI                                                                                                                                                                                                 |
| `test-usb-bios`, `test-usb-efi`                                                              | USB stick image boot, BIOS and UEFI                                                                                                                                                                                              |
| `test-multivol-x64`                                                                          | Boot entries from a second disk                                                                                                                                                                                                  |
| `test-parts-x64`                                                                             | Boot entries from a data partition                                                                                                                                                                                               |
| `test-pwd-x64`, `test-pwd-aa64`                                                              | Correct password boots                                                                                                                                                                                                           |
| `test-pwddeny-x64`, `test-pwddeny-aa64`                                                      | Wrong password is denied                                                                                                                                                                                                         |
| `test-pwdbad-x64`                                                                            | A damaged password hash stops the boot                                                                                                                                                                                           |
| `test-bigfile-x64`                                                                           | Kernel with a long file name and more than 128KB                                                                                                                                                                                 |
| `test-fullmenu-x64`                                                                          | A menu longer than the screen, very long names in the scan                                                                                                                                                                       |
| `test-menu-x64`, `test-menu-aa64`, `test-bios-menu`                                          | Arrow keys, Enter and a submenu                                                                                                                                                                                                  |
| `test-longcmd-x64`                                                                           | A long command line arrives whole, one that the kernel would cut is refused                                                                                                                                                      |
| `test-otherloader-x64`                                                                       | Default loader (`BOOTX64.EFI`) of another disk                                                                                                                                                                                   |
| `test-nogop-x64`                                                                             | Boot without a display adapter                                                                                                                                                                                                   |
| `test-bios-32bit`                                                                            | A CPU without long mode gets a message                                                                                                                                                                                           |
| `test-bios-badaddr`                                                                          | BIOS refuses kernels below 1MB or outside RAM                                                                                                                                                                                    |
| `test-bios-highram`                                                                          | BIOS starts kernels above 1GB and above 4GB                                                                                                                                                                                      |
| `test-bios-bigmap`                                                                           | A memory map with too many entries stops the BIOS boot                                                                                                                                                                           |
| `test-bios-config`, `test-bios-bigfile`                                                      | BIOS menu from `KAM.INI`, kernel over 128KB with a long file name                                                                                                                                                                |
| `test-bios-pwd`, `test-bios-pwdbad`                                                          | BIOS password: right, wrong and broken                                                                                                                                                                                           |
| `test-bios-gpt`                                                                              | BIOS boot from a disk with a GUID partition table                                                                                                                                                                                |
| `test-bios-linux`                                                                            | Linux on BIOS: segments, boot parameters, command line and initrd, below and above 4GB                                                                                                                                           |
| `test-bios-badlinux`                                                                         | BIOS says why a Linux entry cannot start                                                                                                                                                                                         |
| `test-bios-core`                                                                             | BIOS main program far above 64KB; a damaged one stops the boot                                                                                                                                                                   |
| `test-bios-cfgvol`                                                                           | BIOS takes `KAM.INI` from the named volume only                                                                                                                                                                                  |
| `test-noacpi-aa64`                                                                           | Boot without ACPI tables: the loader writes to no guessed serial port                                                                                                                                                            |
| `test-secboot-x64`, `test-secboot-aa64`                                                      | Secure Boot: shim, key enrollment, signed files start, unsigned and ELF files do not                                                                                                                                             |
| `test-fs`                                                                                    | Host test: ext2/3/4 images of `mke2fs` and XFS, btrfs, NTFS, exFAT, LVM and LUKS images that Linux wrote, compared file by file, and damaged images under AddressSanitizer                                                       |
| `test-ext-x64`, `test-ext-aa64`                                                              | Linux from an ext4 partition by UUID and label, through symbolic links                                                                                                                                                           |
| `test-fsboot-x64`, `test-fsboot-aa64`, `test-bios-fsboot`                                    | Linux from an XFS partition, a btrfs subvolume and a logical volume; on BIOS also `KAM.INI` with a password from there                                                                                                           |
| `test-subvol-x64`, `test-subvol-aa64`, `test-bios-subvol`                                    | A boot entry inside a btrfs subvolume is found without `KAM.INI`                                                                                                                                                                 |
| `test-twodisks-x64`, `test-twodisks-aa64`, `test-bios-twodisks`                              | Linux from a btrfs volume in stripes over two disks (BIOS: two partitions)                                                                                                                                                       |
| `test-luks-x64`, `test-luks-aa64`, `test-bios-luks`                                          | Kernels from an encrypted disk: right and wrong passphrase, disk opened from the menu, no key left in the memory of the guest after the kernel took over                                                                         |
| `test-keys-x64`, `test-keys-aa64`, `test-bios-keys`                                          | Passphrase and password on a Turkish keyboard, with keys pressed by their place: line in `KAM.INI`, Tab, AltGr, Caps Lock                                                                                                        |
| `test-bios-ext`, `test-bios-extpwd`                                                          | BIOS: kernel, `KAM.INI` and password from an ext partition                                                                                                                                                                       |
| `test-bls-x64`, `test-bls-aa64`, `test-bios-bls`                                             | A new kernel becomes the default without a change to KAM, several initrd files, unified kernel image, entry on a USB stick                                                                                                       |
| `test-edit-x64`, `test-edit-aa64`, `test-bios-edit`                                          | Change a command line in the menu for one start, also that of a unified kernel image                                                                                                                                             |
| `test-state-x64`, `test-state-aa64`, `test-bios-state`                                       | The last and the previous entry are marked, `default saved`, recovery entries; on BIOS only the sector of `STATE` changes                                                                                                        |
| `test-bios-stateext`, `test-bios-statedeny`, `test-statedeny-x64`, `test-statedeny-aa64`     | The same with `STATE` on ext4, checked by `e2fsck`; no write without the password or into another file                                                                                                                           |
| `test-theme-x64`, `test-theme-aa64`, `test-bios-theme`                                       | The menu has the colors and the logo of `KAM.INI`, checked on a screenshot; a damaged logo is left out                                                                                                                           |
| `test-bootlog-x64`, `test-bootlog-aa64`                                                      | `BOOT.LOG` keeps its size and its place, a short log leaves no text of a longer one, and the shorter file of an old version grows once                                                                                           |
| `test-editpwd-x64`, `test-editpwd-aa64`                                                      | The password comes before the editor and counts for one start                                                                                                                                                                    |
| `test-bios-home`                                                                             | BIOS finds `KAM.INI` in `boot/KAM` of a system without a `/boot` partition                                                                                                                                                       |
| `test-installed-x64`                                                                         | KAM next to its own shim on the ESP of a Linux system: the menu lists only programs that start another system                                                                                                                    |
| `check-install`                                                                              | `shellcheck` finds nothing in the installer                                                                                                                                                                                      |
| `test-install`                                                                               | Not in `test-all`: install into a real Debian 13 or Ubuntu 26.04 on BIOS, UEFI and Secure Boot, start it with KAM, uninstall, start it with GRUB. Needs `IMAGE=` (raw cloud image) and `PACKAGES=` (see `tests/test_install.py`) |
| `complexity`                                                                                 | No function above cyclomatic complexity 10                                                                                                                                                                                       |

Three more targets boot a kernel that you supply. They are not part of
`test-all`:

```sh
make test-linux-real-bios KERNEL=vmlinuz-virt INITRD=initramfs-virt
make test-linux-real-x64 KERNEL=vmlinuz-virt INITRD=initramfs-virt
make test-linux-real-aa64 KERNEL=vmlinuz-virt INITRD=initramfs-virt
make test-live-real-x64 ISO=debian-live-13.8.0-amd64-standard.iso
make test-live-real-bios ISO=debian-live-13.8.0-amd64-standard.iso
```

## Install on a Linux system

Take the package for your system from the release page, or build it with
`make packages` (needs `rpmbuild`).

```sh
sudo apt install ./kam-bootloader_*_all.deb      # Debian, Ubuntu
sudo dnf install ./kam-bootloader-*.noarch.rpm   # Fedora
sudo tar -C / --no-same-owner -xzf kam-bootloader-*.tar.gz  # others
```

The package alone does not change how the computer starts. This does:

```sh
sudo kam-install install
```

- `kam-install status` shows what starts the computer, and
  `sudo kam-install uninstall` gives the start back to the boot loader from
  before. Removing the package does the same.
- New kernels come into the menu by themselves. On Debian and Ubuntu a hook
  writes an entry for each kernel in `/boot`. The options come from
  `/etc/kernel/cmdline`, which `kam-install install` fills from the running
  system. After a change of that file run `sudo kam-install entries`.
- `/boot` must be on ext2, ext3, ext4, XFS, btrfs or FAT, in a partition or in
  a linear or striped logical volume (LVM). On BIOS all of the volume must be
  on one disk. The installer refuses btrfs with RAID 5 or 6, and thin, RAID
  or cached logical volumes, and changes nothing then.
- `/boot` may be on a partition with LUKS encryption, see
  [Encrypted disks](#encrypted-disks). KAM then asks for the passphrase at
  every start, before the menu. On BIOS it does not remember the last entry
  in that case.
- On btrfs, `/boot` must be in the default subvolume or in one at the top of
  the volume, such as `@`.
- UEFI: KAM gets its own directory `EFI/KAM` and becomes the first boot
  entry. The other boot entries stay, the boot menu of the firmware starts
  them.
- UEFI with Secure Boot: `kam-install` makes a key for this computer and
  signs KAM with it. It asks for a password. Restart and press a key within
  10 seconds when the blue screen comes. Select Enroll MOK, Continue, Yes,
  and type the password. Then run `sudo kam-install install` again. The boot
  order changes only then. The key stays in `/var/lib/kam`, only root can
  read it. Whoever is root can sign programs with it.
- KAM uses the shim of your system, because that one trusts the kernels of
  your system. The packages also hold the shim of Debian, for a system that
  has none.
- An update of GRUB can put GRUB first again. `kam-install status` shows it,
  and `sudo kam-install install` brings KAM back.
- BIOS: KAM goes to empty sectors before the first partition, or into the
  BIOS boot partition of a GPT disk. The boot loader that is there keeps its
  sectors. If there is not enough room, nothing is written.
- BIOS, when the computer does not start any more: start a Linux system from
  a USB stick, mount the root partition on `/mnt`, and put the old boot code
  back. `sda` is the disk of the system:

  ```sh
  sudo dd if=/mnt/var/lib/kam/mbr.before of=/dev/sda bs=440 count=1
  ```

## Configuration (`KAM/KAM.INI`)

Line-based, no allocation, unknown sections/keys are ignored:

```ini
timeout 5
default 1
password_salt COST164
password_hash <64 hex chars of SHA-256(salt + password)>

[kernel]
label My Kernel
path \KAM\KERNEL.ELF

[chain]
label Hello
path \KAM\HELLO.EFI

[iso]
label Test ISO
path \KAM\TEST.ISO

[linux]
label Test Linux
path \KAM\VMLINUZ
initrd \KAM\INITRD.IMG
cmdline kam-test console=ttyS0

[menu]
label Older kernels

[linux]
label Test Linux, previous
path \KAM\VMLINUZ.OLD

[main]
```

- `[menu]` opens a submenu: the entries below it go there, until the next
  `[menu]` or `[main]`. Entries that KAM finds itself stay in the main
  menu.
- `default` counts the lines of the main menu. A submenu stands for its
  first entry.
- In the menu, use the arrow keys, Page Up/Down, Home, End and Enter.
  Esc goes back from a submenu. The key in front of an entry starts it at
  once. The countdown stops when you move the selection.
- `e` opens the command line of the selected Linux or `.efi` entry, for
  example to add `nomodeset`. Enter starts the entry with the changed line,
  Esc goes back. The change counts for this start only. With a password
  set, KAM asks for it before it shows the line.
- The command line inside a unified kernel image can be changed too, but
  not with Secure Boot on: the kernel ignores the change then.
- `[last]` marks the entry that was started last, `[previous]` the one
  before it: after a bad kernel update that is the kernel that worked.
  `default saved` makes the last one the default. The countdown then
  starts an older kernel too, until you choose another one.
- KAM keeps the two in the file `STATE` next to `KAM.INI`. `kam-install`
  makes that file. KAM never makes it and never changes its size. KAM does
  not write to XFS or btrfs, so on a BIOS computer with `/boot` there it does
  not remember the last entry. On UEFI the file is on the EFI partition. Without
  `kam-install`, make it on Linux in the directory of `KAM.INI`:

  ```sh
  { printf KAMSTATE; head -c 504 /dev/zero; } > STATE
  ```

- The submenu "Recovery mode" is the last item. It has every Linux entry
  of this disk again, without `quiet` and `splash` and with
  `single nomodeset`. A line `recovery` in `KAM.INI` names other options.
  With Secure Boot on, unified kernel images are not in there.
- `single` asks for the password of root. If root has none, as on many Debian
  systems, nobody gets in. Set one with `sudo passwd root` before you need
  it. On Ubuntu `kam-install` writes `recovery nomodeset` instead, which opens
  the recovery menu of Ubuntu.
- `keyboard` names the keyboard layout for the password of the menu and for
  the passphrase of an encrypted disk. Put it above the first `[...]` line:

  ```ini
  keyboard trq
  ```

  | Line                  | Layout                  |
  |-----------------------|-------------------------|
  | `us`                  | US, also without a line |
  | `trq`, `trf`          | Turkish Q, Turkish F    |
  | `uk`                  | UK                      |
  | `de`, `de-nodeadkeys` | German                  |
  | `fr`, `fr-nodeadkeys` | French                  |
  | `es`, `es-nodeadkeys` | Spanish                 |

  `kam-install` takes the layout from Linux and writes the line, except when
  one is there. The prompt shows the layout, and Tab changes it for this
  start. The editor of the command line keeps the US layout.
- UEFI firmware does not report every key. There, type digits on the row above
  the letters, not on the number block. The key beside the left Shift key
  (`<` and `>` on many keyboards) does nothing. Tab to the US layout has both
  characters.
- On BIOS the key beside the left Shift key gives no character together with
  AltGr. With a USB keyboard some BIOSes do not report this key at all. Tab to
  the US layout helps there too.
- On a serial line, UEFI takes the characters as they come. On BIOS a serial
  line counts as a US keyboard, so press Tab until the layout is US.
- Colors and a logo for the menu, above the first `[...]` line:

  ```ini
  background #181c28
  text #d8dce8
  selected_background #f0a840
  selected_text #000000
  logo \KAM\LOGO.BMP
  ```

  All of these lines are optional. KAM picks readable colors for those that
  are missing. The logo is a BMP picture without compression, with 24 or 32
  bits, on the partition of `KAM.INI`. A logo that is too large for the
  screen is left out. On BIOS the menu has the nearest of the 16 text
  colors and no logo.
- An entry with a `volume` line takes its files from that partition. Name
  it by the UUID that `lsblk -f` shows, or by its label:

  ```ini
  [linux]
  label Debian
  volume 15c26993-ac30-424a-9c4b-faec4434d234
  path /vmlinuz
  initrd /initrd.img
  cmdline root=UUID=15c26993-ac30-424a-9c4b-faec4434d234 ro
  ```

  Without that line the files are on the volume of `KAM.INI`. File names
  on ext2, ext3, ext4, XFS and btrfs are case-sensitive.
- KAM does not read NTFS files that are compressed or encrypted, and never
  writes to NTFS.
- On btrfs a path starts at the top of the volume and names the subvolume:
  `path /@/boot/vmlinuz`. KAM looks for boot entries, and on BIOS for
  `KAM.INI`, in the default subvolume, at the top and in the subvolumes
  there. It does not look into the snapshots below them.
- On UEFI, KAM also lists the `KERNEL.ELF`, `.EFI` and `.ISO` files in the
  root and in `/boot` of Linux partitions.

### Linux live systems on an ISO file

Put the ISO on a partition that KAM can read. A FAT volume takes no file
above 4 GB, ext4 does. On UEFI, KAM finds ISO files in the usual places by
itself. On BIOS, or for another place, `KAM.INI` names the file:

```ini
[iso]
label Ubuntu 26.04
volume 1234-ABCD
path /iso/ubuntu-26.04.1-desktop-amd64.iso
```

- The ISO is one line in the menu. When you choose it, a second menu shows
  its own entries, such as "Try or Install" and "Safe graphics". Esc goes
  back. The countdown of the main menu counts there too, and then starts the
  entry that the ISO has as its default. The key `e` changes the options.
- KAM takes these entries from the file `boot/grub/loopback.cfg` on the ISO.
  Ubuntu 26.04, Debian 13 live, Fedora Workstation 44 and Arch Linux are
  tested. An ISO without that file is copied into RAM on UEFI and does not
  start on BIOS.
- KAM reads the kernel and the initrd from the ISO. The live system then
  looks for the ISO file by itself. So the path of the ISO must have no spaces
  or quotes, and the disk must not be encrypted. On a logical volume, Ubuntu
  and Fedora find the ISO, Debian and Arch do not. On btrfs the file must be
  in the default subvolume.
- With Secure Boot, the shim of your computer may not know the maker of the
  kernel on the ISO. On UEFI, KAM then copies the ISO into RAM and starts its
  own loader.
- KAM leaves out an entry whose options do not say where the ISO is, because
  its system would not find its files. The entries "Start installer" of the
  Debian live ISO are such entries.

### Windows setup from an ISO file

On UEFI, KAM starts the setup of Windows from the ISO file that Microsoft
offers. The file stays as it is, and KAM does not copy it into RAM.

- Put the ISO on an NTFS or exFAT partition. Windows itself has to read that
  partition. So the ISO cannot be on ext4, XFS, btrfs, a logical volume or
  an encrypted disk. FAT does not work either. KAM says so in a message.
- KAM finds the ISO in the root of the partition by itself. For another place
  write an `[iso]` entry with `volume` and `path`, as for a Linux ISO.
- When the setup asks for the disk, you can choose the free space on the disk
  of the ISO, or another disk. The setup reads its files from the partition of
  the ISO, so KAM protects it: Windows refuses to delete or format it. For this,
  a file `KAM-LOCK.SYS` of 2 MB is made in the root of the partition. You
  can delete it after the setup. Without 2 MB of free space there is no
  protection: a message says so, and the setup starts after 30 seconds.
- Do not try to delete that partition with `diskpart` either. Windows refuses,
  but the ISO is detached by the try and the setup fails. Start again then.
- KAM puts a small program into the setup, in memory only. It attaches the ISO
  as a CD drive again after Windows has started, and then the setup goes on.
  It works with Secure Boot too.
- Tested with Windows 11 26H2 for x64 in QEMU. A changed ISO that starts
  Windows in its own way (with a `winpeshl.ini`) is refused.
- On BIOS, KAM does not start a Windows ISO.

### Encrypted disks

KAM opens partitions that `cryptsetup` made as LUKS1 or LUKS2 with the cipher
`aes-xts-plain64`, which is the usual one. The passphrase may use PBKDF2,
Argon2i or Argon2id. KAM reads from such a disk and never writes to it.

- An encrypted disk is one line in the menu: "Open the encrypted disk ...".
  KAM asks for the passphrase only when you choose that line. After that its
  kernels are in the menu.
- To open a disk before the menu, put a line above the first `[...]` line of
  `KAM.INI`. Its UUID is what `cryptsetup luksUUID` shows:

  ```ini
  unlock 3f0c2a5e-6f0b-4c0e-9d55-0d6c6f1b7a10
  ```

  You have three tries. Esc goes on to the menu without the disk. The Linux
  entries of this disk count as those of the disk that KAM started from.
- When KAM on a BIOS computer finds no `KAM.INI` outside of the encrypted
  disks, it asks for the passphrase at once.
- Linux asks for the passphrase again. KAM does not hand it over.
- The prompt shows the keyboard layout, and Tab changes it. See `keyboard` in
  the part about `KAM.INI`. When `KAM.INI` itself is on the encrypted disk of
  a BIOS computer, `kam-install` writes the layout into the boot code. Run
  `kam-install install` again after a change.
- With the usual settings of LUKS2, KAM needs up to 1 GB of free RAM and some
  seconds for each key slot to check a passphrase (3 seconds on an Apple M1
  Max). `cryptsetup luksConvertKey` can lower the costs of a key slot.
- KAM wipes the keys from memory before a kernel takes over. UEFI firmware
  keeps the last typed keys in its own buffers, and KAM cannot wipe those.
- A logical volume may be on an encrypted partition. The other way round, an
  encrypted logical volume, does not work. Neither do detached headers, tokens
  such as a TPM, and disks whose encryption is still being changed.

### Entries of Linux systems

KAM reads these files at every boot, from each partition that it can read:

- `/loader/entries/*.conf`, or `/boot/loader/entries/*.conf` when the first
  directory is missing. Fedora, for example, writes such a file for every
  kernel.
- `/EFI/Linux/*.efi` (or `/boot/EFI/Linux/*.efi`): a kernel, its initrd and
  its command line in one file. UEFI only.

They follow the entries of `KAM.INI`. Without `KAM.INI` the first of them
is the default. Such entries on other disks than the one KAM started from
come at the end of the menu, so a USB stick does not take over the default.
BIOS reads the boot drive only.

- KAM does not list an entry that it cannot start: another architecture, a
  `devicetree`, a `profile`, a network address, or an `.efi` file on BIOS.
- An entry whose boot counter in the file name is used up goes to the end.
  KAM does not change the counter.
- A whole word like `$kernelopts` in an entry gets its value from
  `grub2/grubenv`. A `$` inside a word stays as it is.

Generate the password lines with:

```sh
python3 tools/mkpasswd.py --timeout 5
```

The tool asks for the password. Use 1 to 63 ASCII characters: the boot
prompt takes no others. Only the salted hash is stored; the password
itself is never written anywhere.

- The password lines work anywhere in the file.
- A password setting that cannot work (a damaged hash, a misspelled key)
  stops the boot with a message. So does a `KAM.INI` that cannot be read
  or is larger than 32768 bytes. Repair the file from another system.
- The same file works on UEFI and BIOS, with the same password. The BIOS
  path starts `[kernel]` and `[linux]` entries and says so for the others.
  It reads the boot drive only: `KAM.INI` comes from the first partition with
  a `KAM` or `boot/KAM` directory, or from the FAT boot image of a CD.
- Anyone who can write to the ESP can remove the password lines.

## Secure Boot

PCs with Secure Boot on start only signed programs. KAM uses shim, a
small loader that Microsoft signed: shim starts KAM, and KAM is signed
with your own key. You add the key once, on the PC itself.

1. Make a key. Keep `kam.key` secret and outside the repository:

   ```sh
   openssl req -x509 -newkey rsa:2048 -nodes -sha256 -days 3650 \
     -subj "/CN=My KAM key" -keyout kam.key -out kam.crt
   ```

2. Build the USB image. The build downloads shim from Debian and checks
   its SHA-256:

   ```sh
   make usb-secboot-img SB_KEY=/path/kam.key SB_CERT=/path/kam.crt
   ```

3. Write `build/usb_secboot.img` to a USB stick and start the PC from it.
   The first start shows `Security Violation`. Press Enter, press any key
   within 10 seconds, then select: Enroll key from disk, the USB volume,
   `kam-secure-boot.cer`, Continue, Yes, Reboot.

- Sign your kernels and `.EFI` programs with the same key:
  `osslsigncode sign -h sha256 -certs kam.crt -key kam.key -in vmlinuz -out vmlinuz.signed`.
  Programs signed by Microsoft start too.
- `[kernel]` entries do not start while Secure Boot is on, because an ELF
  file carries no signature.
- `KAM.INI` and the initrd are not signed. Anyone who can write to the
  ESP can change them, the kernel command line included.
- On some PCs you must first allow the "Microsoft 3rd Party UEFI CA" in
  the firmware settings.

## Image builders

- `tools/mkesp.py`: partitioned ESP disk image (bootable FAT16 ESP,
  optional second data partition, or partitionless superfloppy for
  El Torito EFI boot images). Pure Python, no mtools.
- `tools/mkiso.py`: minimal ISO9660 image with El Torito catalog,
  carrying both a BIOS boot path and an EFI boot image.
- `tools/mkusb.py`: USB stick image: MBR + stage2 in the gap before the
  first partition + one FAT volume (`mkesp.py --superfloppy`). BIOS and
  UEFI read the same `KAM.INI` and kernels from it. `make usb-img`
  builds an example, `build/usb.img`. With `--gpt` the disk has a GUID
  partition table and stage2 is in a BIOS boot partition. With
  `--config-volume` the BIOS path takes `KAM.INI` from the volume with
  this UUID or label and from no other.
- `tools/mkstage2.py`: joins the parts of the BIOS loader and writes the
  checksum of its main program.
- `tools/mkpkg.py`: the `.deb` package and the archive for other systems.
- `tools/addpart.py`: adds a file system image to an MBR disk image as its
  next partition.
- `tools/isoinfo.py`, `tools/imgcheck.py`, `tools/fatread.py`:
  host-side inspectors used by the tests (ISO listing, FAT structural
  audit, file extraction).

## CI

`.github/workflows/ci.yaml` installs the Linux dependencies above and
runs `make test-all` on `ubuntu-latest` for every push and pull request.
A second job builds the packages and installs the `.deb` and the `.rpm`.

## License

MIT, see `LICENSE`. The directory `third_party` holds parts of zstd
(BSD-3-Clause), zlib (zlib licence), BearSSL (MIT), Monocypher
(BSD-2-Clause) and the keyboard layouts of xkeyboard-config (MIT), each with its own `LICENSE`.
`make licenses` writes the licence texts of all foreign code in a release to
`build/THIRD_PARTY_LICENSES.txt`. The packages hold that file.