# Secure Boot images and tests, included by the Makefile.
#
# shim (signed by Microsoft) starts KAM as GRUBX64.EFI or GRUBAA64.EFI,
# which is signed with the key of the user. shim comes from pinned Debian
# packages, the test firmware from pinned Ubuntu packages, all checked by
# SHA-256.
SHIM := $(BUILD)/shim
SNAPSHOT := https://snapshot.debian.org/file
LAUNCHPAD := https://launchpad.net/ubuntu/+archive/primary/+files
EDK2_VER := 2025.11-3ubuntu7.4
OVMF_SHA := 209664fecfa07129d1b7d1efe34199bb61f09d9e9f1face28d23b1f511b576b4
AAVMF_SHA := fff3b064b429b0c5f84d896dda60ec96e5747b206b4012b8f870cf994789e792

# shim-signed 1.51+16.1-2 and shim-helpers-*-signed 1+16.1+2 (MokManager).
# snapshot.debian.org names a file by its SHA-1.
SHIM_VERSION := 16.1
SHIM_ID_x64 := 41c37e9daf9c9166ad3c98db4943f35b16e7ef77
SHIM_SHA_x64 := 993868c31cca3eab054a0c51c124a4a8b3904f49fb002feb4b09cb9415200e74
MOKM_ID_x64 := 114c51efcf48c1134c8401e880725b6d362fe801
MOKM_SHA_x64 := 6a6d340710ffc067198af33785d1e04836b2cc0d259ec4b080a06604d333a8cb
SHIM_ID_aa64 := a335a26fa0393af87e9c05128b9766fbdc803f95
SHIM_SHA_aa64 := ad83dab5f01f550344e71dce28ef9d50d02251c96699828c1899c6d284f5cf54
MOKM_ID_aa64 := 5abb188a0e63a1b4e100213f750258b8baf0474c
MOKM_SHA_aa64 := d1eab420871ff3d5f7cc93836274f6873fd1960db171f6d6231b276f68c1cd1a

# This shim carries the signatures of both Microsoft CAs, 2011 and 2023: PCs
# that trust only one of them start it too.
$(SHIM)/shim%.efi.signed:
	python3 tools/fetchdeb.py --url $(SNAPSHOT)/$(MOKM_ID_$*) \
	  --sha256 $(MOKM_SHA_$*) --out $(SHIM) usr/lib/shim/mm$*.efi.signed
	python3 tools/fetchdeb.py --url $(SNAPSHOT)/$(SHIM_ID_$*) \
	  --sha256 $(SHIM_SHA_$*) --out $(SHIM) usr/lib/shim/shim$*.efi.signed

# Its licence, for the packages that carry it.
$(SHIM)/doc/copyright:
	python3 tools/fetchdeb.py --url $(SNAPSHOT)/$(SHIM_ID_x64) \
	  --sha256 $(SHIM_SHA_x64) --out $(SHIM)/doc \
	  usr/share/doc/shim-signed/copyright

$(SHIM)/OVMF_VARS_4M.ms.fd:
	python3 tools/fetchdeb.py --url $(LAUNCHPAD)/ovmf-generic_$(EDK2_VER)_all.deb \
	  --sha256 $(OVMF_SHA) --out $(SHIM) \
	  usr/share/OVMF/OVMF_CODE_4M.secboot.fd usr/share/OVMF/OVMF_VARS_4M.ms.fd

$(SHIM)/AAVMF_VARS.ms.fd:
	python3 tools/fetchdeb.py --url $(LAUNCHPAD)/qemu-efi-aarch64_$(EDK2_VER)_all.deb \
	  --sha256 $(AAVMF_SHA) --out $(SHIM) \
	  usr/share/AAVMF/AAVMF_CODE.secboot.fd usr/share/AAVMF/AAVMF_VARS.ms.fd

# Your key. Without SB_KEY and SB_CERT the build makes a throwaway key that
# is good for the tests only.
SB_KEY ?= $(BUILD)/sb_test.key
SB_CERT ?= $(BUILD)/sb_test.crt
$(BUILD)/sb_test.crt:
	@mkdir -p $(BUILD)
	openssl req -x509 -newkey rsa:2048 -nodes -sha256 -days 30 \
	  -subj "/CN=KAM throwaway test key" -keyout $(BUILD)/sb_test.key -out $@

# Changes only when another certificate comes: file times do not tell that
# build/ still holds files signed with the key of the build before.
$(BUILD)/sb_cert.id: $(SB_CERT) FORCE
	@openssl x509 -in $(SB_CERT) -noout -fingerprint -sha256 > $@.new
	@if cmp -s $@.new $@; then rm $@.new; else mv $@.new $@; fi
FORCE:

.PRECIOUS: $(BUILD)/sb_%.signed
$(BUILD)/sb_%.signed: $(BUILD)/% $(BUILD)/sb_cert.id
	@rm -f $@
	osslsigncode sign -h sha256 -certs $(SB_CERT) -key $(SB_KEY) -in $< -out $@

# MokManager takes only lower-case .cer names on some firmware.
SB_CER := kam-secure-boot.cer
$(BUILD)/$(SB_CER): $(BUILD)/sb_cert.id
	openssl x509 -in $(SB_CERT) -outform DER -out $@

# What every Secure Boot volume holds: $(call sb_files,x64,X64)
sb_files = --$(1) $(SHIM)/shim$(1).efi.signed \
	  --extra $(BUILD)/sb_BOOT$(2).EFI.signed:EFI/BOOT/grub$(1).efi \
	  --extra $(SHIM)/mm$(1).efi.signed:EFI/BOOT/mm$(1).efi \
	  --extra $(BUILD)/$(SB_CER):$(SB_CER) \
	  --extra $(BUILD)/sb_HELLO$(2).EFI.signed:KAM/HELLO.EFI

# --- USB stick for PCs with Secure Boot on or off, and for BIOS machines
usb-secboot-img: $(BUILD)/usb_secboot.img
$(BUILD)/usb_secboot.img: $(BUILD)/mbr.bin $(BUILD)/stage2.bin \
  $(BUILD)/kernel-x64.elf $(SHIM)/shimx64.efi.signed $(BUILD)/$(SB_CER) \
  $(BUILD)/sb_BOOTX64.EFI.signed $(BUILD)/sb_HELLOX64.EFI.signed \
  $(BUILD)/bootlog.new
	python3 tools/mkesp.py --out $(BUILD)/esp_usb_sb.img --force --superfloppy \
	  $(call sb_files,x64,X64) \
	  --extra $(BUILD)/bootlog.new:KAM/BOOT.LOG \
	  --extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF
	python3 tools/mkusb.py --mbr $(BUILD)/mbr.bin --stage2 $(BUILD)/stage2.bin \
	  --esp $(BUILD)/esp_usb_sb.img --out $@

# --- Tests
$(BUILD)/testcfg-sb.ini:
	@mkdir -p $(BUILD)
	printf '%s\n' 'timeout 3' \
	  '[chain]' 'label Signed' 'path \KAM\HELLO.EFI' \
	  '[chain]' 'label Unsigned' 'path \KAM\UNSIGNED.EFI' \
	  '[linux]' 'label Signed Linux' 'path \KAM\VMLINUZ' \
	  'initrd \KAM\INITRD.IMG' 'cmdline kam-test console=ttyS0' \
	  '[kernel]' 'label ELF' 'path \KAM\KERNEL.ELF' \
	  '[linux]' 'label Signed Linux on ext4' 'volume $(EXT_UUID)' \
	  'path /vmlinuz' 'initrd /initrd.img' \
	  'cmdline kam-test console=ttyS0' \
	  '[linux]' 'label Unsigned Linux on ext4' 'volume $(EXT_UUID)' \
	  'path /boot/unsigned' 'initrd /initrd.img' \
	  'cmdline kam-test console=ttyS0' \
	  '[chain]' 'label Kernel in one file' 'path \KAM\ONEFILE.EFI' \
	  '[iso]' 'label Live system, signed' 'path \KAM\SIGNED.ISO' \
	  '[iso]' 'label Live system, unsigned' 'path \KAM\UNSIGNED.ISO' \
	  '[iso]' 'label Live system of others' 'path \KAM\FOREIGN.ISO' > $@

SB_ARCH_x64 := X64
SB_ARCH_aa64 := AA64
$(BUILD)/esp_sb_x64.img: $(BUILD)/sb_BOOTX64.EFI.signed \
  $(BUILD)/sb_HELLOX64.EFI.signed $(BUILD)/kernel-x64.elf
$(BUILD)/esp_sb_aa64.img: $(BUILD)/sb_BOOTAA64.EFI.signed \
  $(BUILD)/sb_HELLOAA64.EFI.signed $(BUILD)/kernel-aa64.elf
$(BUILD)/esp_sb_%.img: $(SHIM)/shim%.efi.signed $(BUILD)/$(SB_CER) \
  $(BUILD)/sb_vmlinuz-%.bin.signed $(BUILD)/test_initrd.img \
  $(BUILD)/testcfg-sb.ini $(BUILD)/ext_sb_%.img $(BUILD)/sb_uki_%.efi.signed \
  $(BUILD)/loopback.cfg $(BUILD)/vmlinuz-%.bin
	$(call live_iso,$(BUILD)/sb_live_$*.iso,$(BUILD)/sb_vmlinuz-$*.bin.signed)
	$(call live_iso,$(BUILD)/sb_unsigned_$*.iso,$(BUILD)/vmlinuz-$*.bin)
	python3 tools/mkesp.py --out $(BUILD)/sb_isoesp_$*.img --force \
	  --sectors 16384 --superfloppy \
	  --$* $(BUILD)/sb_HELLO$(SB_ARCH_$*).EFI.signed
	$(call live_iso,$(BUILD)/sb_foreign_$*.iso,$(BUILD)/vmlinuz-$*.bin,\
	  EFI=$(BUILD)/sb_isoesp_$*.img)
	python3 tools/mkesp.py --out $@ --force $(call sb_files,$*,$(SB_ARCH_$*)) \
	  --extra $(BUILD)/sb_uki_$*.efi.signed:KAM/ONEFILE.EFI \
	  --extra $(BUILD)/HELLO$(SB_ARCH_$*).EFI:KAM/UNSIGNED.EFI \
	  --extra $(BUILD)/sb_vmlinuz-$*.bin.signed:KAM/VMLINUZ \
	  --extra $(BUILD)/test_initrd.img:KAM/INITRD.IMG \
	  --extra $(BUILD)/kernel-$*.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/sb_live_$*.iso:KAM/SIGNED.ISO \
	  --extra $(BUILD)/sb_unsigned_$*.iso:KAM/UNSIGNED.ISO \
	  --extra $(BUILD)/sb_foreign_$*.iso:KAM/FOREIGN.ISO \
	  --extra $(BUILD)/testcfg-sb.ini:KAM/KAM.INI
	python3 tools/addpart.py $@ $(BUILD)/ext_sb_$*.img

SB_VARS_x64 := OVMF_VARS_4M.ms.fd
SB_VARS_aa64 := AAVMF_VARS.ms.fd
SB_QEMU_x64 = qemu-system-x86_64 -machine q35,smm=on \
	  -global driver=cfi.pflash01,property=secure,value=on \
	  -drive if=pflash,format=raw,unit=0,readonly=on,file=$(SHIM)/OVMF_CODE_4M.secboot.fd \
	  -drive if=pflash,format=raw,unit=1,file=$(BUILD)/sb_vars_x64.fd \
	  -drive format=raw,file=$(BUILD)/esp_sb_x64.img -nographic -net none
SB_QEMU_aa64 = qemu-system-aarch64 -M virt -cpu cortex-a72 -m 1024 \
	  -drive if=pflash,format=raw,unit=0,readonly=on,file=$(SHIM)/AAVMF_CODE.secboot.fd \
	  -drive if=pflash,format=raw,unit=1,file=$(BUILD)/sb_vars_aa64.fd \
	  -drive format=raw,file=$(BUILD)/esp_sb_aa64.img -nographic -net none

# One boot of the enrolled machine: $(call sb_boot,ARCH,NAME,KEY,EXPECT)
sb_boot = python3 tools/expect_boot.py $(BUILD)/test_sb_$(1)_$(2).log 120 \
	  'Booting 1 in' '$(3)' '$(4)' -- $(SB_QEMU_$(1))

# The way a user goes: shim does not know the key yet and starts
# MokManager, the user enrolls the certificate and restarts. The firmware
# itself never learns the key. Then every other kind of entry gets a boot.
test-secboot-x64: $(SHIM)/$(SB_VARS_x64)
test-secboot-aa64: $(SHIM)/$(SB_VARS_aa64)
test-secboot-x64 test-secboot-aa64: test-secboot-%: $(BUILD)/esp_sb_%.img
	cp $(SHIM)/$(SB_VARS_$*) $(BUILD)/sb_vars_$*.fd
	python3 tools/expect_boot.py $(BUILD)/test_sb_$*.log 240 \
	  'Security Violation' '\r' 'Press any key' '\r' \
	  'Enroll key from disk' '\d\r' 'Select Key' '\r' \
	  '$(SB_CER)' '\d\r' '[Enroll MOK]' '\d\r' \
	  'Enroll the key(s)?' '\d\r' 'Reboot' '\r' \
	  'Booting 1 in' '' 'KAM-HELLO' -- $(SB_QEMU_$*)
	$(call sb_boot,$*,unsigned,2,not signed with a trusted key)
	! grep -a -q "KAM-HELLO" $(BUILD)/test_sb_$*_unsigned.log
	$(call sb_boot,$*,linux,3,KAM-LINUX-OK)
	$(call sb_boot,$*,elf,4,an ELF kernel cannot be verified)
	! grep -a -q "KAM-KERNEL" $(BUILD)/test_sb_$*_elf.log
	$(call sb_boot,$*,ext,5,KAM-LINUX-OK)
	$(call sb_boot,$*,extunsigned,6,not signed with a trusted key)
	! grep -a -q "KAM-LINUX" $(BUILD)/test_sb_$*_extunsigned.log
	python3 tools/expect_boot.py $(BUILD)/test_sb_$*_iso.log 120 \
	  'Booting 1 in' '8' 'KAM live system' '2' 'KAM-LINUX-OK' -- $(SB_QEMU_$*)
	python3 tools/expect_boot.py $(BUILD)/test_sb_$*_isounsigned.log 120 \
	  'Booting 1 in' '9' 'KAM live system' '2' \
	  'not signed with a trusted key' -- $(SB_QEMU_$*)
	! grep -a -q "KAM-LINUX" $(BUILD)/test_sb_$*_isounsigned.log
	python3 tools/expect_boot.py $(BUILD)/test_sb_$*_isoforeign.log 120 \
	  'Booting 1 in' '\d\d\d\d\d\d\d\d\d\r' 'KAM live system' '2' \
	  'MB into RAM' '' 'KAM-HELLO' -- $(SB_QEMU_$*)
	! grep -a -q "KAM-LINUX" $(BUILD)/test_sb_$*_isoforeign.log
	python3 tools/expect_boot.py $(BUILD)/test_sb_$*_uki.log 120 \
	  'Booting 1 in' '\d\d\d\d\d\de' 'command line cannot be changed' '7' \
	  'KAM-UKI-OK' -- $(SB_QEMU_$*)
	! grep -a -q "Enter: start" $(BUILD)/test_sb_$*_uki.log

.PHONY: FORCE usb-secboot-img test-secboot-x64 test-secboot-aa64
