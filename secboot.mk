# Secure Boot images and tests, included by the Makefile.
#
# shim (signed by Microsoft) starts KAM as GRUBX64.EFI or GRUBAA64.EFI,
# which is signed with the key of the user. shim and the test firmware come
# from pinned Ubuntu packages, checked by SHA-256.
SHIM := $(BUILD)/shim
SHIM_VER := 1.59+15.8-0ubuntu2
EDK2_VER := 2025.11-3ubuntu7.4
SHIM_SHA_x64 := f8ed71ce2d91a304b6d5eb84997f846f331b554578bc02dbfe78e13ad8ac81a9
SHIM_SHA_aa64 := 48f6301b173cf306cb2ae52aee0b290ded10d01c782fec4b29d73cd5621a5cc4
OVMF_SHA := 209664fecfa07129d1b7d1efe34199bb61f09d9e9f1face28d23b1f511b576b4
AAVMF_SHA := fff3b064b429b0c5f84d896dda60ec96e5747b206b4012b8f870cf994789e792
DEB_ARCH_x64 := amd64
DEB_ARCH_aa64 := arm64

# "dualsigned" carries the signatures of both Microsoft CAs, 2011 and 2023.
$(SHIM)/shim%.efi.dualsigned:
	python3 tools/fetchdeb.py --deb shim-signed_$(SHIM_VER)_$(DEB_ARCH_$*).deb \
	  --sha256 $(SHIM_SHA_$*) --out $(SHIM) \
	  usr/lib/shim/shim$*.efi.dualsigned usr/lib/shim/mm$*.efi

$(SHIM)/OVMF_VARS_4M.ms.fd:
	python3 tools/fetchdeb.py --deb ovmf-generic_$(EDK2_VER)_all.deb \
	  --sha256 $(OVMF_SHA) --out $(SHIM) \
	  usr/share/OVMF/OVMF_CODE_4M.secboot.fd usr/share/OVMF/OVMF_VARS_4M.ms.fd

$(SHIM)/AAVMF_VARS.ms.fd:
	python3 tools/fetchdeb.py --deb qemu-efi-aarch64_$(EDK2_VER)_all.deb \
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

.PRECIOUS: $(BUILD)/sb_%.signed
$(BUILD)/sb_%.signed: $(BUILD)/% $(BUILD)/sb_cert.id
	@rm -f $@
	osslsigncode sign -h sha256 -certs $(SB_CERT) -key $(SB_KEY) -in $< -out $@

# MokManager takes only lower-case .cer names on some firmware.
SB_CER := kam-secure-boot.cer
$(BUILD)/$(SB_CER): $(BUILD)/sb_cert.id
	openssl x509 -in $(SB_CERT) -outform DER -out $@

# What every Secure Boot volume holds: $(call sb_files,x64,X64)
# Changes only when another certificate comes: file times do not tell that
# build/ still holds files signed with the key of the build before.
$(BUILD)/sb_cert.id: $(SB_CERT) FORCE
	@openssl x509 -in $(SB_CERT) -noout -fingerprint -sha256 > $@.new
	@if cmp -s $@.new $@; then rm $@.new; else mv $@.new $@; fi
FORCE:

sb_files = --$(1) $(SHIM)/shim$(1).efi.dualsigned \
	  --extra $(BUILD)/sb_BOOT$(2).EFI.signed:EFI/BOOT/grub$(1).efi \
	  --extra $(SHIM)/mm$(1).efi:EFI/BOOT/mm$(1).efi \
	  --extra $(BUILD)/$(SB_CER):$(SB_CER) \
	  --extra $(BUILD)/sb_HELLO$(2).EFI.signed:KAM/HELLO.EFI

# --- USB stick for PCs with Secure Boot on or off, and for BIOS machines
usb-secboot-img: $(BUILD)/usb_secboot.img
$(BUILD)/usb_secboot.img: $(BUILD)/mbr.bin $(BUILD)/stage2.bin \
  $(BUILD)/kernel-x64.elf $(SHIM)/shimx64.efi.dualsigned $(BUILD)/$(SB_CER) \
  $(BUILD)/sb_BOOTX64.EFI.signed $(BUILD)/sb_HELLOX64.EFI.signed
	python3 tools/mkesp.py --out $(BUILD)/esp_usb_sb.img --force --superfloppy \
	  $(call sb_files,x64,X64) \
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
	  '[kernel]' 'label ELF' 'path \KAM\KERNEL.ELF' > $@

SB_ARCH_x64 := X64
SB_ARCH_aa64 := AA64
$(BUILD)/esp_sb_x64.img: $(BUILD)/sb_BOOTX64.EFI.signed \
  $(BUILD)/sb_HELLOX64.EFI.signed $(BUILD)/kernel-x64.elf
$(BUILD)/esp_sb_aa64.img: $(BUILD)/sb_BOOTAA64.EFI.signed \
  $(BUILD)/sb_HELLOAA64.EFI.signed $(BUILD)/kernel-aa64.elf
$(BUILD)/esp_sb_%.img: $(SHIM)/shim%.efi.dualsigned $(BUILD)/$(SB_CER) \
  $(BUILD)/sb_vmlinuz-%.bin.signed $(BUILD)/test_initrd.img \
  $(BUILD)/testcfg-sb.ini
	python3 tools/mkesp.py --out $@ --force $(call sb_files,$*,$(SB_ARCH_$*)) \
	  --extra $(BUILD)/HELLO$(SB_ARCH_$*).EFI:KAM/UNSIGNED.EFI \
	  --extra $(BUILD)/sb_vmlinuz-$*.bin.signed:KAM/VMLINUZ \
	  --extra $(BUILD)/test_initrd.img:KAM/INITRD.IMG \
	  --extra $(BUILD)/kernel-$*.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/testcfg-sb.ini:KAM/KAM.INI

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

.PHONY: FORCE usb-secboot-img test-secboot-x64 test-secboot-aa64
