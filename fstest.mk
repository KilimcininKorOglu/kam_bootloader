# Tests with Linux file systems, included by the Makefile. The volumes come
# from the real tools, not from code of this project.
MKE2FS ?= $(firstword $(wildcard /opt/homebrew/opt/e2fsprogs/sbin/mke2fs \
                                 /usr/sbin/mke2fs /sbin/mke2fs) mke2fs)
EXT_UUID := 15c26993-ac30-424a-9c4b-faec4434d234
EXT_LABEL := kam-root

# --- The readers on the host, with images of every flavour and damaged ones
$(BUILD)/fscheck: tests/fscheck.c $(CORE_SRCS) $(THIRD_HOST) $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	cc $(CORE_LINK) -O1 tests/fscheck.c -o $@ \
	  -g -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra

test-fs: $(BUILD)/fscheck
	python3 tests/test_fs.py $(BUILD)/fscheck $(MKE2FS)

# --- Boot from an ext4 partition: a Linux system with /vmlinuz and
# /initrd.img as links into /boot, the way Debian has them. HIDDEN.EFI is
# too deep: the scan must not walk through a whole system.
$(BUILD)/testcfg-ext.ini:
	@mkdir -p $(BUILD)
	printf '%s\n' 'timeout 3' \
	  '[linux]' 'label Linux on ext4' 'volume $(EXT_UUID)' \
	  'path /vmlinuz' 'initrd /initrd.img' \
	  'cmdline kam-test console=ttyS0' \
	  '[linux]' 'label Unsigned Linux on ext4' 'volume $(EXT_LABEL)' \
	  'path /boot/unsigned' 'initrd /initrd.img' \
	  'cmdline kam-test console=ttyS0' \
	  '[chain]' 'label Nowhere' 'volume no-such-disk' 'path /HELLO.EFI' > $@

# $(call ext_volume,OUT,SIGNED KERNEL,UNSIGNED KERNEL,EFI PROGRAM)
ext_volume = rm -rf $(1).tree && mkdir -p $(1).tree/boot/deep && \
	cp $(2) $(1).tree/boot/vmlinuz-6.12.1 && \
	cp $(3) $(1).tree/boot/unsigned && \
	cp $(BUILD)/test_initrd.img $(1).tree/boot/initrd.img-6.12.1 && \
	cp $(4) $(1).tree/boot/ONEXT.EFI && \
	cp $(4) $(1).tree/boot/deep/HIDDEN.EFI && \
	ln -s ../vmlinuz.efi $(1).tree/boot/LINKED.EFI && \
	ln -s boot/ONEXT.EFI $(1).tree/vmlinuz.efi && \
	ln -s boot/vmlinuz-6.12.1 $(1).tree/vmlinuz && \
	ln -s /boot/initrd.img-6.12.1 $(1).tree/initrd.img && \
	$(MKE2FS) -q -F -t ext4 -L $(EXT_LABEL) -U $(EXT_UUID) \
	  -d $(1).tree $(1) 16M && rm -rf $(1).tree

$(BUILD)/ext_%.img: $(BUILD)/vmlinuz-%.bin $(BUILD)/test_initrd.img hello-%
	$(call ext_volume,$@,$<,$<,$(BUILD)/HELLO$(SB_ARCH_$*).EFI)

$(BUILD)/esp_ext_%.img: uefi-% $(BUILD)/ext_%.img $(BUILD)/testcfg-ext.ini
	python3 tools/mkesp.py --out $@ --force --$* $(BUILD)/BOOT$(SB_ARCH_$*).EFI \
	  --startup-nsh --sectors 32768 \
	  --extra $(BUILD)/testcfg-ext.ini:KAM/KAM.INI
	python3 tools/addpart.py $@ $(BUILD)/ext_$*.img

EXT_QEMU_x64 = qemu-system-x86_64 \
	  -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_ext_x64.img -nographic -net none
EXT_QEMU_aa64 = qemu-system-aarch64 -M virt -cpu cortex-a72 \
	  -bios $(QEMU_AA64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_ext_aa64.img -nographic -net none \
	  -device ramfb
# $(call ext_boot,ARCH,NAME,KEY,EXPECT)
ext_boot = python3 tools/expect_boot.py $(BUILD)/test_ext_$(1)_$(2).log 90 \
	  'Booting 1 in' '$(3)' '$(4)' -- $(EXT_QEMU_$(1))

test-ext-x64 test-ext-aa64: test-ext-%: $(BUILD)/esp_ext_%.img
	$(call ext_boot,$*,linux,,KAM-LINUX-OK)
	$(call ext_boot,$*,scan,4,KAM-HELLO)
	grep -a -q "ONEXT.EFI" $(BUILD)/test_ext_$*_scan.log
	grep -a -q "LINKED.EFI" $(BUILD)/test_ext_$*_scan.log || \
	  (echo "FAIL: a link out of /boot is not in the menu"; exit 1)
	! grep -a -q "HIDDEN.EFI" $(BUILD)/test_ext_$*_scan.log
	$(call ext_boot,$*,nowhere,3,volume unavailable)
	grep -a -q "no volume no-such-disk" $(BUILD)/test_ext_$*_nowhere.log

# --- The same with Secure Boot on: the signature of a kernel on ext4 counts,
# and a kernel without one is refused.
$(BUILD)/ext_sb_%.img: $(BUILD)/sb_vmlinuz-%.bin.signed \
  $(BUILD)/vmlinuz-%.bin $(BUILD)/test_initrd.img hello-%
	$(call ext_volume,$@,$<,$(BUILD)/vmlinuz-$*.bin,$(BUILD)/HELLO$(SB_ARCH_$*).EFI)

# --- BIOS: the kernel is on ext4, KAM.INI on FAT.
$(BUILD)/testcfg-biosext.ini:
	@mkdir -p $(BUILD)
	printf '%s\n' 'timeout 1' '[kernel]' 'label Kernel on ext4' \
	  'volume $(EXT_UUID)' 'path /kernel' > $@

$(BUILD)/ext_bios.img: $(BUILD)/kernel-big.elf
	rm -rf $@.tree && mkdir -p $@.tree/boot
	cp $(BUILD)/kernel-big.elf $@.tree/boot/kernel-6.12.1
	ln -s boot/kernel-6.12.1 $@.tree/kernel
	$(MKE2FS) -q -F -t ext4 -U $(EXT_UUID) -d $@.tree $@ 16M && rm -rf $@.tree

test-bios-ext: $(BIOS_PARTS) $(BUILD)/ext_bios.img $(BUILD)/testcfg-biosext.ini
	$(call bios_disk,bios_ext,--extra $(BUILD)/testcfg-biosext.ini:KAM/KAM.INI)
	python3 tools/addpart.py $(BUILD)/bios_ext.img $(BUILD)/ext_bios.img
	$(call bios_run,bios_ext,'KAM-KERNEL-OK')

# --- BIOS: \KAM is on the ext4 partition alone, so the password in its
# KAM.INI counts although a FAT volume comes first.
$(BUILD)/ext_biospwd.img: $(BUILD)/kernel-x64.elf $(BUILD)/testpwd.ini
	rm -rf $@.tree && mkdir -p $@.tree/KAM
	cp $(BUILD)/kernel-x64.elf $@.tree/KAM/KERNEL.ELF
	cp $(BUILD)/testpwd.ini $@.tree/KAM/KAM.INI
	$(MKE2FS) -q -F -t ext2 -b 1024 -L $(EXT_LABEL) -d $@.tree $@ 4M
	rm -rf $@.tree

test-bios-extpwd: $(BIOS_PARTS) $(BUILD)/ext_biospwd.img
	$(call bios_disk,bios_extpwd,--extra $(BUILD)/kernel-x64.elf:KERNEL.ELF)
	python3 tools/addpart.py $(BUILD)/bios_extpwd.img $(BUILD)/ext_biospwd.img
	$(call bios_run,bios_extpwd,'KAM-KERNEL-OK',kamboot\r)
	$(call bios_run,bios_extpwd,'access denied',wrong\r)
	! grep -a -q "KAM-KERNEL" $(BUILD)/test_bios_extpwd.log

# --- BIOS: the first partition has a \KAM without a password. stage2 names
# the ext volume, so only the KAM.INI there counts. Without that volume the
# boot stops.
test-bios-cfgvol: $(BIOS_PARTS) $(BUILD)/ext_biospwd.img
	$(call bios_disk,bios_cfgvol,--extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF,\
	  --config-volume $(EXT_LABEL))
	$(call bios_run,bios_cfgvol,'volume with KAM.INI is missing')
	! grep -a -q "KAM-KERNEL" $(BUILD)/test_bios_cfgvol.log
	python3 tools/addpart.py $(BUILD)/bios_cfgvol.img $(BUILD)/ext_biospwd.img
	$(call bios_run,bios_cfgvol,'access denied',wrong\r)
	! grep -a -q "KAM-KERNEL" $(BUILD)/test_bios_cfgvol.log
	$(call bios_run,bios_cfgvol,'KAM-KERNEL-OK',kamboot\r)

# --- BIOS: a root file system without a /boot partition has KAM.INI in
# /boot/KAM. The first disk has no other \KAM. On the second one there is a
# \KAM without KAM.INI, which must not hide the password.
$(BUILD)/ext_bioshome.img: $(BUILD)/testpwd.ini
	rm -rf $@.tree && mkdir -p $@.tree/boot/KAM
	cp $(BUILD)/testpwd.ini $@.tree/boot/KAM/KAM.INI
	$(MKE2FS) -q -F -t ext4 -L $(EXT_LABEL) -d $@.tree $@ 4M
	rm -rf $@.tree

$(BUILD)/ext_bioshome2.img: $(BUILD)/kernel-x64.elf $(BUILD)/testpwd.ini
	rm -rf $@.tree && mkdir -p $@.tree/boot/KAM $@.tree/KAM
	cp $(BUILD)/testpwd.ini $@.tree/boot/KAM/KAM.INI
	cp $(BUILD)/kernel-x64.elf $@.tree/KAM/KERNEL.ELF
	$(MKE2FS) -q -F -t ext4 -L $(EXT_LABEL) -d $@.tree $@ 4M
	rm -rf $@.tree

test-bios-home: $(BIOS_PARTS) $(BUILD)/ext_bioshome.img \
  $(BUILD)/ext_bioshome2.img
	$(call bios_disk,bios_home,--extra $(BUILD)/kernel-x64.elf:KERNEL.ELF)
	python3 tools/addpart.py $(BUILD)/bios_home.img $(BUILD)/ext_bioshome.img
	$(call bios_run,bios_home,'access denied',wrong\r)
	$(call bios_disk,bios_home2,--extra $(BUILD)/kernel-x64.elf:KERNEL.ELF,\
	  --config-volume $(EXT_LABEL))
	python3 tools/addpart.py $(BUILD)/bios_home2.img $(BUILD)/ext_bioshome2.img
	$(call bios_run,bios_home2,'access denied',wrong\r)
	! grep -a -q "KAM-KERNEL" $(BUILD)/test_bios_home2.log
	$(call bios_run,bios_home2,'KAM-KERNEL-OK',kamboot\r)

# --- The other file systems, on images that Linux wrote (tests/mkfixtures.py).
# UEFI: a Linux system with /vmlinuz and /initrd.img as links into /boot.
# BIOS: the only \KAM is on that volume too, with a password.
FS_BOOTS := xfs lvm btrfs
FS_UUID := 5c26993a-ac30-424a-9c4b-faec4434d234

# The system is in this directory of the volume.
FS_ROOT_btrfs := /@

$(BUILD)/testcfg-fs-%.ini: fstest.mk
	@mkdir -p $(BUILD)
	printf '%s\n' 'timeout 3' '[linux]' 'label Linux on another disk' \
	  'volume $(FS_UUID)' 'path $(FS_ROOT_$*)/vmlinuz' \
	  'initrd $(FS_ROOT_$*)/initrd.img' \
	  'cmdline kam-test console=ttyS0' > $@

$(BUILD)/testpwd-fs-%.ini: $(BUILD)/testpwd.ini fstest.mk
	sed 's,^path .*,path $(FS_ROOT_$*)/KAM/KERNEL.ELF,' $< > $@

$(BUILD)/fs_%_x64.img: tests/images/%-boot.img.xz $(BUILD)/vmlinuz-x64.bin \
  $(BUILD)/kernel-x64.elf $(BUILD)/testpwd-fs-%.ini
	python3 -B tests/fill_image.py $< $@ vmlinuz=$(BUILD)/vmlinuz-x64.bin \
	  KERNEL.ELF=$(BUILD)/kernel-x64.elf KAM.INI=$(BUILD)/testpwd-fs-$*.ini

$(BUILD)/fs_%_aa64.img: tests/images/%-boot.img.xz $(BUILD)/vmlinuz-aa64.bin
	python3 -B tests/fill_image.py $< $@ vmlinuz=$(BUILD)/vmlinuz-aa64.bin

FS_QEMU_x64 = qemu-system-x86_64 -nographic -net none \
	  -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW)
FS_QEMU_aa64 = qemu-system-aarch64 -M virt -cpu cortex-a72 -nographic \
	  -net none -device ramfb -bios $(QEMU_AA64_FW)

# $(call fs_boot,ARCH,FILE SYSTEM)
define fs_boot
	python3 tools/mkesp.py --out $(BUILD)/esp_$(2)_$(1).img --force \
	  --$(1) $(BUILD)/BOOT$(SB_ARCH_$(1)).EFI --startup-nsh --sectors 32768 \
	  --extra $(BUILD)/testcfg-fs-$(2).ini:KAM/KAM.INI
	python3 tools/addpart.py $(BUILD)/esp_$(2)_$(1).img $(BUILD)/fs_$(2)_$(1).img
	python3 tools/expect_boot.py $(BUILD)/test_$(2)_$(1).log 90 \
	  'Booting 1 in' '' KAM-LINUX-OK -- $(FS_QEMU_$(1)) \
	  -drive format=raw,file=$(BUILD)/esp_$(2)_$(1).img

endef

test-fsboot-x64: $(FS_BOOTS:%=$(BUILD)/fs_%_x64.img)
test-fsboot-aa64: $(FS_BOOTS:%=$(BUILD)/fs_%_aa64.img)
test-fsboot-x64 test-fsboot-aa64: test-fsboot-%: uefi-% \
  $(FS_BOOTS:%=$(BUILD)/testcfg-fs-%.ini)
	$(foreach f,$(FS_BOOTS),$(call fs_boot,$*,$(f)))

define bios_fs_boot
	$(call bios_disk,bios_$(1),--extra $(BUILD)/kernel-x64.elf:KERNEL.ELF)
	python3 tools/addpart.py $(BUILD)/bios_$(1).img $(BUILD)/fs_$(1)_x64.img
	$(call bios_run,bios_$(1),'KAM-KERNEL-OK',kamboot\r)
	$(call bios_run,bios_$(1),'access denied',wrong\r)
	! grep -a -q "KAM-KERNEL" $(BUILD)/test_bios_$(1).log

endef

test-bios-fsboot: $(BIOS_PARTS) $(FS_BOOTS:%=$(BUILD)/fs_%_x64.img)
	$(foreach f,$(FS_BOOTS),$(call bios_fs_boot,$(f)))

# --- btrfs: KAM finds the boot entry in the subvolume @ by itself.
test-subvol-x64 test-subvol-aa64: test-subvol-%: uefi-% \
  $(BUILD)/fs_btrfs_%.img
	python3 tools/mkesp.py --out $(BUILD)/esp_subvol_$*.img --force \
	  --$* $(BUILD)/BOOT$(SB_ARCH_$*).EFI --startup-nsh --sectors 32768
	python3 tools/addpart.py $(BUILD)/esp_subvol_$*.img \
	  $(BUILD)/fs_btrfs_$*.img
	python3 tools/expect_boot.py $(BUILD)/test_subvol_$*.log 90 \
	  'KAM in a subvolume' '' KAM-LINUX-OK -- $(FS_QEMU_$*) \
	  -drive format=raw,file=$(BUILD)/esp_subvol_$*.img

test-bios-subvol: $(BIOS_PARTS) $(BUILD)/bzimage.bin
	python3 -B tests/fill_image.py tests/images/btrfs-boot.img.xz \
	  $(BUILD)/fs_subvol.img vmlinuz=$(BUILD)/bzimage.bin
	$(call bios_disk,bios_subvol,--extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF)
	python3 tools/addpart.py $(BUILD)/bios_subvol.img $(BUILD)/fs_subvol.img
	$(call bios_run,bios_subvol,'KAM-LINUX-OK')
	grep -a -q "KAM in a subvolume" $(BUILD)/test_bios_subvol.log

# --- btrfs in stripes over two disks. On UEFI each member is a disk of its
# own, on BIOS both are partitions of the boot drive.
$(BUILD)/testcfg-two.ini: fstest.mk
	@mkdir -p $(BUILD)
	printf '%s\n' 'timeout 3' '[linux]' 'label Linux on two disks' \
	  'volume 00000005-ac30-424a-9c4b-faec4434d234' 'path /vmlinuz' \
	  'initrd /initrd.img' 'cmdline kam-test console=ttyS0' > $@

# $(call two_disks,NAME,KERNEL): NAME_1.img and NAME_2.img. The partitions
# start at 1MB and have 130MB.
two_disks = python3 -B tests/fill_image.py tests/images/btrfs-two.img.xz \
	  $(BUILD)/$(1).img vmlinuz=$(2) && \
	dd if=$(BUILD)/$(1).img of=$(BUILD)/$(1)_1.img bs=1048576 skip=1 \
	  count=130 2> /dev/null && \
	dd if=$(BUILD)/$(1).img of=$(BUILD)/$(1)_2.img bs=1048576 skip=131 \
	  count=130 2> /dev/null

test-twodisks-x64 test-twodisks-aa64: test-twodisks-%: uefi-% \
  $(BUILD)/vmlinuz-%.bin $(BUILD)/testcfg-two.ini
	$(call two_disks,two_$*,$(BUILD)/vmlinuz-$*.bin)
	python3 tools/mkesp.py --out $(BUILD)/esp_two_$*.img --force \
	  --$* $(BUILD)/BOOT$(SB_ARCH_$*).EFI --startup-nsh --sectors 32768 \
	  --extra $(BUILD)/testcfg-two.ini:KAM/KAM.INI
	python3 tools/expect_boot.py $(BUILD)/test_two_$*.log 90 \
	  'Booting 1 in' '' KAM-LINUX-OK -- $(FS_QEMU_$*) \
	  -drive format=raw,file=$(BUILD)/esp_two_$*.img \
	  -drive format=raw,file=$(BUILD)/two_$*_2.img \
	  -drive format=raw,file=$(BUILD)/two_$*_1.img

test-bios-twodisks: $(BIOS_PARTS) $(BUILD)/bzimage.bin $(BUILD)/testcfg-two.ini
	$(call two_disks,two_bios,$(BUILD)/bzimage.bin)
	$(call bios_disk,bios_two,--extra $(BUILD)/testcfg-two.ini:KAM/KAM.INI)
	python3 tools/addpart.py $(BUILD)/bios_two.img $(BUILD)/two_bios_2.img
	python3 tools/addpart.py $(BUILD)/bios_two.img $(BUILD)/two_bios_1.img
	$(call bios_run,bios_two,'KAM-LINUX-OK')

.PHONY: test-twodisks-x64 test-twodisks-aa64 test-bios-twodisks
.PHONY: test-subvol-x64 test-subvol-aa64 test-bios-subvol
.PHONY: test-fsboot-x64 test-fsboot-aa64 test-bios-fsboot
.PHONY: test-fs test-ext-x64 test-ext-aa64 test-bios-ext test-bios-extpwd \
  test-bios-cfgvol test-bios-home
