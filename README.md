# KAM Bootloader

[![ci](https://github.com/KilimcininKorOglu/kam_bootloader/actions/workflows/ci.yaml/badge.svg)](https://github.com/KilimcininKorOglu/kam_bootloader/actions/workflows/ci.yaml)

English | [Türkçe](README.tr.md)

KAM is a boot loader for PCs with UEFI or BIOS and for ARM64 computers with UEFI. It starts Linux, other EFI programs and ISO files from one menu, and it can take the place of GRUB on an installed Linux system. It is written in C and needs no C library.

> **Status:** KAM is tested in QEMU, with real Linux systems and the setup of Windows 11, but not yet on physical computers. Keep a USB stick with a Linux system at hand before you install it.

## Contents

- [Features](#features)
- [Supported platforms](#supported-platforms)
- [Installation](#installation)
- [Start from a USB stick](#start-from-a-usb-stick)
- [The menu](#the-menu)
- [Configuration](#configuration)
- [Entries of Linux systems](#entries-of-linux-systems)
- [Disks and file systems](#disks-and-file-systems)
- [Encrypted disks](#encrypted-disks)
- [ISO files](#iso-files)
- [Secure Boot](#secure-boot)
- [Development](#development)
- [License](#license)

## Features

- **Linux kernels** with initrd and command line, on UEFI and BIOS.
- **New kernels by themselves:** KAM reads the boot entries that Linux systems write (Boot Loader Specification) and, on UEFI, unified kernel images. The newest version comes first, without a change to the settings.
- **Installer:** `kam-install` makes KAM the boot loader of a running Linux system and gives the start back to the old one on request.
- **File systems:** FAT, ext2, ext3, ext4, XFS, btrfs, NTFS and exFAT, also inside of logical volumes (LVM).
- **Encrypted disks:** LUKS1 and LUKS2, with the keyboard layout of the user at the prompt.
- **ISO files:** Linux live systems and the setup of Windows 11 start from the ISO file, without a copy in RAM.
- **Secure Boot** through shim, with a key of your own.
- **Menu:** submenus, up to 128 entries, an editor for the command line, recovery entries, a mark on the last and the previous entry, a password, colors and a logo.

## Supported platforms

|                                        | UEFI x86_64 | UEFI AArch64                  | BIOS x86_64         |
|----------------------------------------|-------------|-------------------------------|---------------------|
| Linux kernels                          | yes         | yes                           | yes, 64-bit kernels |
| Boot entries of Linux systems          | yes         | yes                           | yes                 |
| Unified kernel images, `.EFI` programs | yes         | yes                           | no                  |
| Linux live ISO with `loopback.cfg`     | yes         | yes                           | yes                 |
| Other ISO files, through RAM           | yes         | yes                           | no                  |
| Setup ISO of Windows 11                | yes         | only tested with a test image | no                  |
| ELF64 kernels with the KAM protocol    | yes         | yes                           | yes                 |
| Secure Boot                            | yes         | yes                           | no                  |
| Disks that KAM reads                   | all         | all                           | the boot drive      |
| `kam-install`                          | yes         | not tested on a real system   | yes                 |

- On UEFI, a Linux kernel needs an EFI stub. The initrd needs Linux 5.7 or newer.
- `kam-install` is tested on Debian 13, Ubuntu 26.04 and Fedora 44.

## Installation

Take the package for your system from the [release page](https://github.com/KilimcininKorOglu/kam_bootloader/releases), or [build it](#build).

```sh
sudo apt install ./kam-bootloader_*_all.deb      # Debian, Ubuntu
sudo dnf install ./kam-bootloader-*.noarch.rpm   # Fedora
sudo tar -C / --no-same-owner -xzf kam-bootloader-*.tar.gz  # others
```

The package alone does not change how the computer starts. This does:

```sh
sudo kam-install install
```

The installer makes all checks before it writes anything. On UEFI it needs `efibootmgr`, with Secure Boot also `mokutil`, `sbsign` and `openssl`.

| Command                      | What it does                                                             |
|------------------------------|--------------------------------------------------------------------------|
| `sudo kam-install install`   | Makes KAM the boot loader. Run it again to repair an installation.       |
| `sudo kam-install status`    | Shows what starts the computer                                           |
| `sudo kam-install update`    | Copies the files of a new KAM version. The deb and rpm packages do this. |
| `sudo kam-install entries`   | Writes the boot entries again, after a change of the kernel options      |
| `sudo kam-install uninstall` | Gives the start back to the boot loader from before                      |

Installing a newer deb or rpm package updates KAM. With the tar.gz, run `sudo kam-install update` after you have unpacked it.

Removing the deb or rpm package also gives the start back. `KAM.INI`, `/etc/kernel/cmdline` and `/var/lib/kam` stay on the disk.

### Requirements for `/boot`

- `/boot` must be on ext2, ext3, ext4, XFS, btrfs or FAT, in a partition or in a linear or striped logical volume (LVM). On BIOS all of the volume must be on one disk. The installer refuses btrfs with RAID 5 or 6, and thin, RAID or cached logical volumes, and changes nothing then.
- On btrfs, `/boot` must be in the default subvolume or in one at the top of the volume, such as `@`.
- `/boot` may be on a partition with LUKS encryption, see [Encrypted disks](#encrypted-disks). KAM then asks for the passphrase at every start, before the menu. On BIOS it does not remember the last entry in that case.

### New kernels

New kernels come into the menu by themselves. On Debian and Ubuntu a hook writes an entry for each kernel in `/boot`. The options come from `/etc/kernel/cmdline`, which `kam-install install` fills from the running system. After a change of that file run `sudo kam-install entries`.

### UEFI

- KAM gets its own directory `EFI/KAM` and becomes the first boot entry. The other boot entries stay, the boot menu of the firmware starts them.
- An update of GRUB can put GRUB first again. `kam-install status` shows it, and `sudo kam-install install` brings KAM back.

### UEFI with Secure Boot

`kam-install` makes a key for this computer and signs KAM with it. You confirm the key once:

1. Run `sudo kam-install install`. It asks for a new password.
2. Restart, and press a key within 10 seconds when the blue screen comes.
3. Select Enroll MOK, Continue, Yes, and type the password.
4. Run `sudo kam-install install` again. The boot order changes only then.

The key stays in `/var/lib/kam`, only root can read it. Whoever is root can sign programs with it. KAM uses the shim of your system, because that one trusts the kernels of your system. The packages also hold the shim of Debian, for a system that has none.

### BIOS

KAM goes to empty sectors before the first partition, or into the BIOS boot partition of a GPT disk. The boot loader that is there keeps its sectors. If there is not enough room, nothing is written.

When the computer does not start any more, start a Linux system from a USB stick, mount the root partition on `/mnt`, and put the old boot code back. `sda` is the disk of the system:

```sh
sudo dd if=/mnt/var/lib/kam/mbr.before of=/dev/sda bs=440 count=1
```

## Start from a USB stick

The release page has a small image for x86_64 computers, `kam-*-usb.img.gz`. It starts on BIOS, and on UEFI with Secure Boot off. For Secure Boot, [build an image with your own key](#a-usb-stick-with-your-own-key).

Write it to a USB stick. **This deletes everything on the stick.** `sdX` is the stick, `lsblk` shows its name:

```sh
gunzip -c kam-*-usb.img.gz | sudo dd of=/dev/sdX bs=4M conv=fsync
```

- On UEFI, the menu also lists the systems on the disks of the computer. On BIOS, KAM reads only the stick.
- The image has no `KAM.INI`. Its first entry is a small test kernel, which starts after 5 seconds, prints a message and stops. Press an arrow key to stop the countdown.
- The stick has one FAT volume of 64 MB. Put your kernels there and a `KAM/KAM.INI` that names them.

## The menu

| Key                                 | What it does                                   |
|-------------------------------------|------------------------------------------------|
| Arrow keys, Page Up/Down, Home, End | Move the selection. This stops the countdown.  |
| Enter                               | Starts the selected entry or opens the submenu |
| The key in front of an entry        | Starts that entry at once                      |
| `e`                                 | Opens the command line of the entry            |
| Esc                                 | Goes back from a submenu or the editor         |

The first row names the version of KAM.

### Change a command line

`e` opens the command line of the selected Linux or `.efi` entry, for example to add `nomodeset`. Enter starts the entry with the changed line. The change counts for this start only. With a password set, KAM asks for it before it shows the line.

The command line inside a unified kernel image can be changed too, but not with Secure Boot on: the kernel ignores the change then.

### Last and previous entry

`[last]` marks the entry that was started last, `[previous]` the one before it. After a bad kernel update that is the kernel that worked. `default saved` in `KAM.INI` makes the last one the default. The countdown then starts an older kernel too, until you choose another one.

KAM keeps the two in the file `STATE` next to `KAM.INI`. `kam-install` makes that file. KAM never makes it and never changes its size. KAM does not write to XFS, btrfs or an encrypted disk, so on a BIOS computer with `/boot` there it does not remember the last entry. On UEFI the file is on the EFI partition. Without `kam-install`, make it on Linux in the directory of `KAM.INI`:

```sh
{ printf KAMSTATE; head -c 504 /dev/zero; } > STATE
```

### Recovery mode

The submenu "Recovery mode" is the last item. It has every Linux entry of this disk again, without `quiet` and `splash` and with `single nomodeset`. A line `recovery` in `KAM.INI` names other options. With Secure Boot on, unified kernel images are not in there.

`single` asks for the password of root. If root has none, as on many Debian systems, nobody gets in. Set one with `sudo passwd root` before you need it. On Ubuntu `kam-install` writes `recovery nomodeset` instead, which opens the recovery menu of Ubuntu.

### Boot log

On UEFI, KAM writes what it did into `KAM/BOOT.LOG` on its own volume. The log names only the outcome of a password check, never the password. The file always has 8 KB. KAM makes it once and then only writes over it, so a start allocates no space on the EFI partition.

## Configuration

The settings are in the text file `KAM/KAM.INI`, on the volume that KAM started from. BIOS takes the file from the first partition with a `KAM` or `boot/KAM` directory, or from the FAT boot image of a CD. The same file works on UEFI and BIOS. It can have up to 32768 bytes.

```ini
timeout 5
default 1

[linux]
label My Linux
path \KAM\VMLINUZ
initrd \KAM\INITRD.IMG
cmdline root=/dev/sda2 ro

[chain]
label Another boot loader
path \EFI\OTHER\LOADER.EFI

[iso]
label Live system
path \KAM\LIVE.ISO

[kernel]
label ELF kernel
path \KAM\KERNEL.ELF

[menu]
label Older kernels

[linux]
label My Linux, previous
path \KAM\VMLINUZ.OLD

[main]
```

A line that starts with `#` or `;` is a comment. KAM ignores sections and keys that it does not know.

### General settings

These lines come before the first `[...]` line. Only the password lines work anywhere in the file.

| Line                                                                 | Meaning                                                                                                                        |
|----------------------------------------------------------------------|--------------------------------------------------------------------------------------------------------------------------------|
| `timeout 5`                                                          | Seconds until the default entry starts, up to 60. `0` starts it at once. Without the line it is 5.                             |
| `default 1`                                                          | Line of the main menu that starts by itself. A submenu stands for its first entry. `default saved` takes the last started one. |
| `recovery single nomodeset`                                          | Options of the recovery entries                                                                                                |
| `keyboard trq`                                                       | [Keyboard layout](#keyboard-layout) for passwords                                                                              |
| `unlock UUID`                                                        | Opens an [encrypted disk](#encrypted-disks) before the menu. Up to 8 lines.                                                    |
| `background`, `text`, `selected_background`, `selected_text`, `logo` | [Colors and logo](#colors-and-logo)                                                                                            |
| `password_salt`, `password_hash`                                     | [Password](#password)                                                                                                          |

### Entries

| Section    | What it starts                                                             |
|------------|----------------------------------------------------------------------------|
| `[linux]`  | A Linux kernel                                                             |
| `[chain]`  | An `.EFI` program, UEFI only                                               |
| `[iso]`    | An [ISO file](#iso-files)                                                  |
| `[kernel]` | An ELF64 kernel with the KAM protocol, not with Secure Boot                |
| `[menu]`   | Opens a submenu: the entries below it go there, until `[menu]` or `[main]` |
| `[main]`   | From here on, entries go into the main menu again                          |

| Line      | Meaning                                                                                   |
|-----------|-------------------------------------------------------------------------------------------|
| `label`   | Text in the menu                                                                          |
| `path`    | The file to start. An entry without it is left out.                                       |
| `volume`  | UUID or label of the partition that holds the files. Without it: the volume of `KAM.INI`. |
| `initrd`  | The initrd of a Linux kernel                                                              |
| `cmdline` | The command line, up to 4095 characters. KAM refuses one that the kernel would cut.       |

`lsblk -f` shows the UUID and the label of a partition:

```ini
[linux]
label Debian
volume 15c26993-ac30-424a-9c4b-faec4434d234
path /vmlinuz
initrd /initrd.img
cmdline root=UUID=15c26993-ac30-424a-9c4b-faec4434d234 ro
```

Entries that KAM finds itself stay in the main menu, after those of `KAM.INI`.

### Password

With a password, KAM starts no entry before it is typed. Write the lines with this tool from the source code. It asks for the password:

```sh
python3 tools/mkpasswd.py --timeout 5
```

- Use 1 to 63 ASCII characters: the prompt takes no others. Only the salted SHA-256 hash is stored, the password itself is never written anywhere.
- A password setting that cannot work (a damaged hash, a misspelled key) stops the boot with a message. So does a `KAM.INI` that cannot be read or is too large. Repair the file from another system.
- Anyone who can write to the partition of `KAM.INI` can remove the password lines.

### Keyboard layout

`keyboard` names the layout for the password of the menu and for the passphrase of an encrypted disk:

| Line                  | Layout                  |
|-----------------------|-------------------------|
| `us`                  | US, also without a line |
| `trq`, `trf`          | Turkish Q, Turkish F    |
| `uk`                  | UK                      |
| `de`, `de-nodeadkeys` | German                  |
| `fr`, `fr-nodeadkeys` | French                  |
| `es`, `es-nodeadkeys` | Spanish                 |

`kam-install` takes the layout from Linux and writes the line, except when one is there. The prompt shows the layout, and Tab changes it for this start. The editor of the command line keeps the US layout.

- UEFI firmware does not report every key. There, type digits on the row above the letters, not on the number block. The key beside the left Shift key (`<` and `>` on many keyboards) does nothing. Tab to the US layout has both characters.
- On BIOS the key beside the left Shift key gives no character together with AltGr. With a USB keyboard some BIOSes do not report this key at all. Tab to the US layout helps there too.
- On a serial line, UEFI takes the characters as they come. On BIOS a serial line counts as a US keyboard, so press Tab until the layout is US.

### Colors and logo

```ini
background #181c28
text #d8dce8
selected_background #f0a840
selected_text #000000
logo \KAM\LOGO.BMP
```

All of these lines are optional. KAM picks readable colors for those that are missing. The logo is a BMP picture without compression, with 24 or 32 bits, on the partition of `KAM.INI`. A logo that is too large for the screen is left out. On BIOS the menu has the nearest of the 16 text colors and no logo.

## Entries of Linux systems

KAM reads these files at every boot, from each partition that it can read:

- `/loader/entries/*.conf`, or `/boot/loader/entries/*.conf` when the first directory is missing. Fedora, for example, writes such a file for every kernel.
- `/EFI/Linux/*.efi` (or `/boot/EFI/Linux/*.efi`): a kernel, its initrd and its command line in one file. UEFI only.

They follow the entries of `KAM.INI`. Without `KAM.INI` the first of them is the default. Such entries on other disks than the one KAM started from come at the end of the menu, so a USB stick does not take over the default.

- KAM does not list an entry that it cannot start: another architecture, a `devicetree`, a `profile`, a network address, or an `.efi` file on BIOS.
- An entry whose boot counter in the file name is used up goes to the end. KAM does not change the counter.
- A whole word like `$kernelopts` in an entry gets its value from `grub2/grubenv`. A `$` inside a word stays as it is.

On UEFI, KAM also lists the `KERNEL.ELF`, `.EFI` and `.ISO` files that it finds on EFI and data partitions, and in the root and in `/boot` of Linux partitions.

## Disks and file systems

| File system      | What KAM reads                                                                                          |
|------------------|---------------------------------------------------------------------------------------------------------|
| FAT              | Files up to 4 GB, long names                                                                            |
| ext2, ext3, ext4 | Files and symbolic links                                                                                |
| XFS              | Files and symbolic links                                                                                |
| btrfs            | Subvolumes, files packed with zlib, lzo or zstd, several disks: single, DUP, RAID 0, 1, 1C3, 1C4 and 10 |
| NTFS             | Files that are not compressed or encrypted                                                              |
| exFAT            | Files                                                                                                   |
| LVM              | Linear and striped logical volumes with one of these file systems                                       |

- File names on ext2, ext3, ext4, XFS and btrfs are case-sensitive.
- On btrfs a path starts at the top of the volume and names the subvolume: `path /@/boot/vmlinuz`. KAM looks for boot entries, and on BIOS for `KAM.INI`, in the default subvolume, at the top and in the subvolumes there. It does not look into the snapshots below them.
- KAM writes only to `BOOT.LOG` and `STATE`. It never writes to XFS, btrfs, NTFS or an encrypted disk. The setup of Windows is the one exception, see [Windows setup](#windows-setup).

## Encrypted disks

KAM opens partitions that `cryptsetup` made as LUKS1 or LUKS2 with the cipher `aes-xts-plain64`, which is the usual one. The passphrase may use PBKDF2, Argon2i or Argon2id.

- An encrypted disk is one line in the menu: "Open the encrypted disk ...". KAM asks for the passphrase only when you choose that line. After that its kernels are in the menu.
- To open a disk before the menu, put a line above the first `[...]` line of `KAM.INI`. Its UUID is what `cryptsetup luksUUID` shows:

  ```ini
  unlock 3f0c2a5e-6f0b-4c0e-9d55-0d6c6f1b7a10
  ```

  You have three tries. Esc goes on to the menu without the disk. The Linux entries of this disk count as those of the disk that KAM started from.
- When KAM on a BIOS computer finds no `KAM.INI` outside of the encrypted disks, it asks for the passphrase at once.
- Linux asks for the passphrase again. KAM does not hand it over.
- The prompt shows the [keyboard layout](#keyboard-layout), and Tab changes it. When `KAM.INI` itself is on the encrypted disk of a BIOS computer, `kam-install` writes the layout into the boot code. Run `sudo kam-install install` again after a change.
- With the usual settings of LUKS2, KAM needs up to 1 GB of free RAM and some seconds for each key slot to check a passphrase (3 seconds on an Apple M1 Max). `cryptsetup luksConvertKey` can lower the costs of a key slot.
- KAM wipes the keys from memory before a kernel takes over. UEFI firmware keeps the last typed keys in its own buffers, and KAM cannot wipe those.
- A logical volume may be on an encrypted partition. The other way round, an encrypted logical volume, does not work. Neither do detached headers, tokens such as a TPM, and disks whose encryption is still being changed.

## ISO files

On UEFI, KAM finds ISO files in the usual places by itself. On BIOS, or for another place, `KAM.INI` names the file:

```ini
[iso]
label Ubuntu 26.04
volume 1234-ABCD
path /iso/ubuntu-26.04.1-desktop-amd64.iso
```

### Linux live systems

Put the ISO on a partition that KAM can read. A FAT volume takes no file above 4 GB, ext4 does.

- The ISO is one line in the menu. When you choose it, a second menu shows its own entries, such as "Try or Install" and "Safe graphics". Esc goes back. The countdown of the main menu counts there too, and then starts the entry that the ISO has as its default. The key `e` changes the options.
- KAM takes these entries from the file `boot/grub/loopback.cfg` on the ISO. Ubuntu 26.04, Debian 13 live, Fedora Workstation 44 and Arch Linux are tested.
- KAM reads the kernel and the initrd from the ISO. The live system then looks for the ISO file by itself. So the path of the ISO must have no spaces or quotes, and the disk must not be encrypted. On a logical volume, Ubuntu and Fedora find the ISO, Debian and Arch do not. On btrfs the file must be in the default subvolume.
- KAM leaves out an entry whose options do not say where the ISO is, because its system would not find its files. The entries "Start installer" of the Debian live ISO are such entries.

### Other ISO files

An ISO without `loopback.cfg` starts on UEFI only. KAM copies it into RAM, shows it to the firmware as a CD drive and starts its default loader. This needs free RAM of the size of the ISO, and firmware with RAM disk support (UEFI 2.6). Some installers do not find their files on such a drive.

With Secure Boot, the shim of your computer may not know the maker of the kernel on a live ISO. KAM then takes this way too.

### Windows setup

On UEFI, KAM starts the setup of Windows from the ISO file that Microsoft offers. The file stays as it is, and KAM does not copy it into RAM.

- Put the ISO on an NTFS or exFAT partition. Windows itself has to read that partition. So the ISO cannot be on ext4, XFS, btrfs, a logical volume or an encrypted disk. FAT does not work either. KAM says so in a message.
- KAM finds the ISO in the root of the partition by itself. For another place write an `[iso]` entry with `volume` and `path`.
- When the setup asks for the disk, you can choose the free space on the disk of the ISO, or another disk. The setup reads its files from the partition of the ISO, so KAM protects it: Windows refuses to delete or format it. For this, a file `KAM-LOCK.SYS` of 2 MB is made in the root of the partition. You can delete it after the setup. Without 2 MB of free space there is no protection: a message says so, and the setup starts after 30 seconds.
- Do not try to delete that partition with `diskpart` either. Windows refuses, but the ISO is detached by the try and the setup fails. Start again then.
- KAM puts a small program into the setup, in memory only. It attaches the ISO as a CD drive again after Windows has started, and then the setup goes on. It works with Secure Boot too.
- Tested with Windows 11 26H2 for x64 in QEMU. A changed ISO that starts Windows in its own way (with a `winpeshl.ini`) is refused.

## Secure Boot

Computers with Secure Boot on start only signed programs. KAM uses shim, a small loader that Microsoft signed: shim starts KAM, and KAM is signed with your own key. For an installed system, `kam-install` does all of this, see [UEFI with Secure Boot](#uefi-with-secure-boot).

- KAM starts files that are signed with your key, by Microsoft, or by a key that your shim knows. It refuses all others.
- Sign your own kernels and `.EFI` programs like this:

  ```sh
  osslsigncode sign -h sha256 -certs kam.crt -key kam.key -in vmlinuz -out vmlinuz.signed
  ```

- `[kernel]` entries do not start while Secure Boot is on, because an ELF file carries no signature.
- `KAM.INI` and the initrd are not signed. Anyone who can write to the EFI partition can change them, the kernel command line included.
- On some computers you must first allow the "Microsoft 3rd Party UEFI CA" in the firmware settings.

### A USB stick with your own key

1. Make a key. Keep `kam.key` secret and outside the repository:

   ```sh
   openssl req -x509 -newkey rsa:2048 -nodes -sha256 -days 3650 \
     -subj "/CN=My KAM key" -keyout kam.key -out kam.crt
   ```

2. Build the USB image. The build downloads shim from Debian and checks its SHA-256:

   ```sh
   make usb-secboot-img SB_KEY=/path/kam.key SB_CERT=/path/kam.crt
   ```

3. Write `build/usb_secboot.img` to a USB stick and start the computer from it. The first start shows `Security Violation`. Press Enter, press any key within 10 seconds, then select: Enroll key from disk, the USB volume, `kam-secure-boot.cer`, Continue, Yes, Reboot.

## Development

### Requirements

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

The defaults of the `Makefile` are the paths of Homebrew. On Linux, name your own:

```sh
make test-all LLVM=/usr/bin \
  QEMU_X64_FW=/usr/share/OVMF/OVMF_CODE_4M.fd \
  QEMU_AA64_FW=/usr/share/AAVMF/AAVMF_CODE.fd
```

The packages and the Secure Boot targets download pinned Debian and Ubuntu packages and check their SHA-256.

### Build

| Command                | Result                                                                               |
|------------------------|--------------------------------------------------------------------------------------|
| `make usb-img`         | `build/usb.img`, the USB image of the release page                                   |
| `make usb-secboot-img` | `build/usb_secboot.img`, signed with your key                                        |
| `make packages-deb`    | The `.deb` package and the tar.gz in `build/packages`                                |
| `make packages`        | The same and the `.rpm` package, needs `rpmbuild`                                    |
| `make licenses`        | `build/THIRD_PARTY_LICENSES.txt`, the license texts of all foreign code in a release |
| `make clean`           | Deletes `build`                                                                      |

These start KAM in QEMU without any checks, so that you can use the menu yourself:

```sh
make run-bios
make run-x64
make run-aa64
```

### Tests

`make test-all` runs every test in the table, except for `test-install`. Each target also runs on its own. The QEMU tests start real firmware (SeaBIOS and OVMF on x86_64, EDK2 on AArch64) and check the serial output. Some also check a screenshot.

<details>
<summary>All test targets</summary>

| Target(s)                                                                                    | What is covered                                                                                                                                                                                                                  |
|----------------------------------------------------------------------------------------------|----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `unittest`                                                                                   | Host tests of the shared code (SHA-256, ELF loader, `KAM.INI`, boot entries, `loopback.cfg`, `STATE`, colors, keyboard layouts, passphrase prompt) and of the image tools                                                        |
| `test-fs`                                                                                    | Host test: ext2/3/4 images of `mke2fs` and XFS, btrfs, NTFS, exFAT, LVM and LUKS images that Linux wrote, compared file by file, and damaged images under AddressSanitizer                                                       |
| `check-msvc`                                                                                 | clang-cl compile check of the UEFI sources for both architectures                                                                                                                                                                |
| `check-install`                                                                              | `shellcheck` finds nothing in the installer                                                                                                                                                                                      |
| `complexity`                                                                                 | No function above cyclomatic complexity 10                                                                                                                                                                                       |
| `test-x64`, `test-aa64`                                                                      | Default boot reaches the test kernel                                                                                                                                                                                             |
| `test-bios`                                                                                  | MBR, stage2 long-mode entry, E820 map, ELF kernel                                                                                                                                                                                |
| `test-chain-x64`, `test-chain-aa64`                                                          | An `.EFI` program through `LoadImage` and `StartImage`                                                                                                                                                                           |
| `test-config-x64`, `test-config-aa64`                                                        | `KAM.INI` labels, timeout, default entry                                                                                                                                                                                         |
| `test-linux-x64`, `test-linux-aa64`                                                          | Linux entry: command line and initrd reach the kernel                                                                                                                                                                            |
| `test-longcmd-x64`                                                                           | A long command line arrives whole, one that the kernel would cut is refused                                                                                                                                                      |
| `test-bigfile-x64`                                                                           | Kernel with a long file name and more than 128 KB                                                                                                                                                                                |
| `test-gop-x64`, `test-gop-aa64`                                                              | Header picture and resolution line, checked on a screenshot                                                                                                                                                                      |
| `test-nogop-x64`                                                                             | Boot without a display adapter                                                                                                                                                                                                   |
| `test-noacpi-aa64`                                                                           | Boot without ACPI tables: the loader writes to no guessed serial port                                                                                                                                                            |
| `test-win-x64`                                                                               | Detection of an installed Windows                                                                                                                                                                                                |
| `test-multivol-x64`                                                                          | Boot entries from a second disk                                                                                                                                                                                                  |
| `test-parts-x64`                                                                             | Boot entries from a data partition                                                                                                                                                                                               |
| `test-otherloader-x64`                                                                       | Default loader (`BOOTX64.EFI`) of another disk                                                                                                                                                                                   |
| `test-menu-x64`, `test-menu-aa64`, `test-bios-menu`                                          | Arrow keys, Enter and a submenu                                                                                                                                                                                                  |
| `test-fullmenu-x64`                                                                          | A menu longer than the screen, very long names in the scan                                                                                                                                                                       |
| `test-theme-x64`, `test-theme-aa64`, `test-bios-theme`                                       | The menu has the colors and the logo of `KAM.INI`, checked on a screenshot, and does not flicker; a damaged logo is left out                                                                                                     |
| `test-edit-x64`, `test-edit-aa64`, `test-bios-edit`                                          | Change a command line in the menu for one start, also that of a unified kernel image                                                                                                                                             |
| `test-editpwd-x64`, `test-editpwd-aa64`                                                      | The password comes before the editor and counts for one start                                                                                                                                                                    |
| `test-pwd-x64`, `test-pwd-aa64`                                                              | Correct password boots                                                                                                                                                                                                           |
| `test-pwddeny-x64`, `test-pwddeny-aa64`                                                      | Wrong password is denied                                                                                                                                                                                                         |
| `test-pwdbad-x64`                                                                            | A damaged password hash stops the boot                                                                                                                                                                                           |
| `test-keys-x64`, `test-keys-aa64`, `test-bios-keys`                                          | Passphrase and password on a Turkish keyboard, with keys pressed by their place: line in `KAM.INI`, Tab, AltGr, Caps Lock                                                                                                        |
| `test-state-x64`, `test-state-aa64`, `test-bios-state`                                       | The last and the previous entry are marked, `default saved`, recovery entries; on BIOS only the sector of `STATE` changes                                                                                                        |
| `test-bios-stateext`, `test-bios-statedeny`, `test-statedeny-x64`, `test-statedeny-aa64`     | The same with `STATE` on ext4, checked by `e2fsck`; no write without the password or into another file                                                                                                                           |
| `test-bootlog-x64`, `test-bootlog-aa64`                                                      | `BOOT.LOG` keeps its size and its place, a short log leaves no text of a longer one, and the shorter file of an old version grows once                                                                                           |
| `test-bls-x64`, `test-bls-aa64`, `test-bios-bls`                                             | A new kernel becomes the default without a change to KAM, several initrd files, unified kernel image, entry on a USB stick                                                                                                       |
| `test-installed-x64`                                                                         | KAM next to its own shim on the ESP of a Linux system: the menu lists only programs that start another system                                                                                                                    |
| `test-ext-x64`, `test-ext-aa64`                                                              | Linux from an ext4 partition by UUID and label, through symbolic links                                                                                                                                                           |
| `test-fsboot-x64`, `test-fsboot-aa64`, `test-bios-fsboot`                                    | Linux from an XFS partition, a btrfs subvolume and a logical volume; on BIOS also `KAM.INI` with a password from there                                                                                                           |
| `test-subvol-x64`, `test-subvol-aa64`, `test-bios-subvol`                                    | A boot entry inside a btrfs subvolume is found without `KAM.INI`                                                                                                                                                                 |
| `test-twodisks-x64`, `test-twodisks-aa64`, `test-bios-twodisks`                              | Linux from a btrfs volume in stripes over two disks (BIOS: two partitions)                                                                                                                                                       |
| `test-luks-x64`, `test-luks-aa64`, `test-bios-luks`                                          | Kernels from an encrypted disk: right and wrong passphrase, disk opened from the menu, no key left in the memory of the guest after the kernel took over                                                                         |
| `test-live-x64`, `test-live-aa64`, `test-livefat-x64`, `test-livefat-aa64`, `test-bios-live` | A Linux live system on an ISO file: its menu, default entry, editor and password, the ISO on ext4 and on FAT                                                                                                                     |
| `test-iso-x64`, `test-iso-aa64`                                                              | ISO9660 and El Torito check of an ISO file                                                                                                                                                                                       |
| `test-isoboot-x64`                                                                           | The loader inside an ISO starts from the RAM disk                                                                                                                                                                                |
| `test-isobig-x64`                                                                            | An ISO larger than the free RAM gets a message                                                                                                                                                                                   |
| `test-winiso`, `test-winiso-x64`, `test-winiso-aa64`, `test-bios-winiso`                     | The setup disc of Windows on an ISO file: the changed `boot.wim` checked with wimlib, the start from NTFS, the refusal on ext4, FAT and BIOS                                                                                     |
| `test-secboot-x64`, `test-secboot-aa64`                                                      | Secure Boot: shim, key enrollment, signed files start, unsigned and ELF files do not                                                                                                                                             |
| `test-cd-bios`, `test-cd-efi`                                                                | El Torito CD boot, BIOS and UEFI                                                                                                                                                                                                 |
| `test-usb-bios`, `test-usb-efi`                                                              | USB stick image boot, BIOS and UEFI                                                                                                                                                                                              |
| `test-bios-32bit`                                                                            | A CPU without long mode gets a message                                                                                                                                                                                           |
| `test-bios-badaddr`                                                                          | BIOS refuses kernels below 1 MB or outside RAM                                                                                                                                                                                   |
| `test-bios-highram`                                                                          | BIOS starts kernels above 1 GB and above 4 GB                                                                                                                                                                                    |
| `test-bios-bigmap`                                                                           | A memory map with too many entries stops the BIOS boot                                                                                                                                                                           |
| `test-bios-config`, `test-bios-bigfile`                                                      | BIOS menu from `KAM.INI`, kernel over 128 KB with a long file name                                                                                                                                                               |
| `test-bios-pwd`, `test-bios-pwdbad`                                                          | BIOS password: right, wrong and broken                                                                                                                                                                                           |
| `test-bios-gpt`                                                                              | BIOS boot from a disk with a GUID partition table                                                                                                                                                                                |
| `test-bios-linux`                                                                            | Linux on BIOS: segments, boot parameters, command line and initrd, below and above 4 GB                                                                                                                                          |
| `test-bios-badlinux`                                                                         | BIOS says why a Linux entry cannot start                                                                                                                                                                                         |
| `test-bios-core`                                                                             | BIOS main program far above 64 KB; a damaged one stops the boot                                                                                                                                                                  |
| `test-bios-cfgvol`                                                                           | BIOS takes `KAM.INI` from the named volume only                                                                                                                                                                                  |
| `test-bios-home`                                                                             | BIOS finds `KAM.INI` in `boot/KAM` of a system without a `/boot` partition                                                                                                                                                       |
| `test-bios-ext`, `test-bios-extpwd`                                                          | BIOS: kernel, `KAM.INI` and password from an ext partition                                                                                                                                                                       |
| `test-install`                                                                               | Not in `test-all`: install into a real Debian 13 or Ubuntu 26.04 on BIOS, UEFI and Secure Boot, start it with KAM, uninstall, start it with GRUB. Needs `IMAGE=` (raw cloud image) and `PACKAGES=` (see `tests/test_install.py`) |

</details>

These targets start files that you supply. They are not part of `test-all`:

```sh
make test-linux-real-bios KERNEL=vmlinuz-virt INITRD=initramfs-virt
make test-linux-real-x64 KERNEL=vmlinuz-virt INITRD=initramfs-virt
make test-linux-real-aa64 KERNEL=vmlinuz-virt INITRD=initramfs-virt
make test-live-real-x64 ISO=debian-live-13.8.0-amd64-standard.iso
make test-live-real-bios ISO=debian-live-13.8.0-amd64-standard.iso
```

For every push and pull request, `.github/workflows/ci.yaml` runs `make test-all` on `ubuntu-latest`. A second job builds the packages and installs the `.deb` and the `.rpm`.

### How it works

- **UEFI:** one C source builds for x86_64 and AArch64. Linux kernels start through their EFI stub: the command line is in `LoadOptions`, the initrd comes through `LoadFile2`. For disks that the firmware cannot read, KAM adds its own file system driver while it runs.
- **BIOS:** a 512-byte MBR loads stage2, which goes from 16-bit real mode to 64-bit long mode and loads the main program. Disk reads and keys go through the BIOS. Linux kernels start with the 64-bit boot protocol of Linux.
- **Shared code:** the settings, the menu, the file systems, encryption and boot entries are the same C code on both. All content of a disk counts as hostile: the readers check every number and are tested with damaged images.

### Source layout

| Path           | Content                                                           |
|----------------|-------------------------------------------------------------------|
| `include/kam/` | Headers                                                           |
| `src/core/`    | Code that UEFI and BIOS share                                     |
| `src/uefi/`    | The UEFI program, both architectures from one source              |
| `src/bios/`    | MBR, stage2 and the main program for BIOS                         |
| `src/windows/` | The small program that attaches the ISO in the setup of Windows   |
| `src/kernel/`  | Test kernel (ELF64)                                               |
| `src/linux/`   | Test programs in the form of a Linux kernel                       |
| `linker/`      | Linker scripts                                                    |
| `install/`     | `kam-install`, the hook for kernel packages and the rpm spec file |
| `tools/`       | Tools for the build and the tests, Python without extra packages  |
| `tests/`       | Host tests, disk images and the installer test                    |
| `third_party/` | Foreign code, see [License](#license)                             |
| `*.mk`         | Parts of the `Makefile`, one for each subject                     |

### Tools

| Tool                                              | Purpose                                                                                                                                                                                  |
|---------------------------------------------------|------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `mkpasswd.py`                                     | Writes the password lines for `KAM.INI`                                                                                                                                                  |
| `mkesp.py`                                        | EFI partition image, with an optional data partition, or one FAT volume without a partition table (`--superfloppy`)                                                                      |
| `mkusb.py`                                        | USB image for BIOS and UEFI. `--gpt` makes a GUID partition table with a BIOS boot partition. With `--config-volume`, BIOS takes `KAM.INI` only from the volume with this UUID or label. |
| `mkiso.py`                                        | ISO image with El Torito boot for BIOS and UEFI                                                                                                                                          |
| `mkstage2.py`                                     | Joins the parts of the BIOS loader and writes the checksum of its main program                                                                                                           |
| `mkpkg.py`                                        | The `.deb` package and the tar.gz                                                                                                                                                        |
| `licenses.py`                                     | Collects the license texts of the foreign code                                                                                                                                           |
| `fetchdeb.py`                                     | Takes files out of a pinned Debian or Ubuntu package                                                                                                                                     |
| `mklayouts.py`                                    | Makes the keyboard layouts from xkeyboard-config                                                                                                                                         |
| `addpart.py`                                      | Adds a file system image to a disk image as its next partition                                                                                                                           |
| `bin2h.py`                                        | Writes a file as a C array                                                                                                                                                               |
| `isoinfo.py`, `imgcheck.py`, `fatread.py`         | Show and check the content of images                                                                                                                                                     |
| `drive_boot.py`, `expect_boot.py`, `shot_boot.py` | Run QEMU for the tests: wait for output, press keys, take a screenshot                                                                                                                   |

## License

MIT, see `LICENSE`. [CHANGELOG.md](CHANGELOG.md) lists the changes of each version.

The directory `third_party` holds parts of zstd (BSD-3-Clause), zlib (zlib license), BearSSL (MIT), Monocypher (BSD-2-Clause) and the keyboard layouts of xkeyboard-config (MIT), each with its own `LICENSE`. The packages hold the license texts of all foreign code in the file `THIRD_PARTY_LICENSES.txt`, which is also on the release page.
