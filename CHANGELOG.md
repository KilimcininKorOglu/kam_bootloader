# Changelog

Releases up to v0.3 are described on the GitHub releases page.

## [0.5] - 2026-12-29

KAM now asks for passwords with your own keyboard layout, and the Windows setup can no longer delete the partition of its ISO file. Installing the new deb or rpm package updates an installed KAM. With the tar.gz, also run `sudo kam-install update`. Tested in QEMU, not yet on physical PCs.

### Added

- **Keyboard layouts:** the passphrase of an encrypted disk and the password of the menu use your layout: Turkish Q and F, US, UK, German, French or Spanish. `kam-install` takes it from Linux, the line `keyboard` in `KAM.INI` sets it, and Tab changes it at the prompt.
- **Windows 11 setup ISO:** the setup refuses to delete or format the partition that holds the ISO file. For this, a file `KAM-LOCK.SYS` of 2 MB is made there. You can delete it after the setup. Without 2 MB of free space there is no protection, and a message says so.

### Fixed

- On UEFI, a start no longer deletes `KAM/BOOT.LOG` and makes it again. A power cut at that moment could damage the EFI partition. The file now has a fixed size of 8 KB, and KAM only writes over it. An update of an installed KAM prepares that file. Without it, the first start still makes the file or changes its size once.

## [0.4] - 2026-12-29

KAM can now be installed on a Linux system in place of GRUB, finds the kernels of that system by itself, and starts Linux and Windows ISO files without a copy in RAM. Tested in QEMU, not yet on physical PCs.

### Added

- **Installation:** `kam-install` makes KAM the boot loader of a running Linux system and gives the start back to the old one on removal. Packages for Debian, Ubuntu and Fedora, and a tar.gz for others. Tested on Debian 13, Ubuntu 26.04 and Fedora 44, all x86_64.
- **Secure Boot after installation:** `kam-install` makes a key for the computer and signs KAM with it. You confirm the key once at the next start.
- **New kernels:** the boot entries (BLS) and unified kernels (UKI) of Linux systems show up in the menu by themselves. On Debian and Ubuntu a hook writes an entry for each kernel.
- **Linux on BIOS:** 64-bit kernels start with initrd and command line.
- **More disks, on UEFI and BIOS:** ext2, ext3, ext4, XFS, btrfs, NTFS and exFAT, and linear or striped LVM volumes. RAID 5/6 of btrfs, and thin or RAID volumes of LVM, are not supported.
- **Encrypted disks:** KAM opens LUKS1 and LUKS2 with a passphrase, typed with the US keyboard layout. Linux asks for it again.
- **Linux ISO files:** live systems start from the ISO file without a copy in RAM, and the boot options of the ISO are a menu of their own. Tested with Debian, Ubuntu, Fedora and Arch Linux. An ISO without a `loopback.cfg` still goes through RAM, on UEFI only.
- **Windows 11 setup ISO:** starts from its file on an NTFS or exFAT partition, on UEFI only. Do not delete that partition in the setup.
- **Menu:** arrow keys, scrolling, submenus, up to 128 entries and command lines of up to 4095 characters.
- **Command line editor:** `e` changes the command line of an entry for one start.
- **Recovery:** a submenu starts each Linux kernel in recovery mode.
- **Last entry:** the menu marks the last and the previous entry. `default saved` in `KAM.INI` starts the last one by itself. This does not work with `KAM.INI` on XFS or btrfs, or on an encrypted disk.
- **Colors and logo:** set in `KAM.INI`. The logo shows on UEFI only.
- The title of the menu shows the version of KAM.

### Changed

- BIOS uses the RAM above 1 GB and also reads `KAM.INI` from `boot/KAM`.
- The menu leaves out programs that do not start a system: the helpers of shim, the shim that starts KAM, and programs for 32-bit firmware.

### Fixed

- Disks that firmware with fast boot leaves alone are in the menu.
- The text cursor no longer underlines a character of the menu on BIOS.
