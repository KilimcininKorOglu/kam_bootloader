# Boot tests with an encrypted disk, included by the Makefile. cryptsetup made
# the disk (tests/mkfixtures.py), its key and its passphrase are known. The
# RAM of the guest is a file, so the tests can look for the key in it.
LUKS_UUID := 00000005-c0de-424a-9c4b-faec4434d234
LUKS_DATA := 2097152
LUKS_PASS := first pass

$(BUILD)/cryptimg: tests/cryptimg.c src/core/crypt.c src/core/mem.c \
  $(THIRD_HOST) $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	cc $(CORE_LINK) -O1 tests/cryptimg.c -o $@ -g \
	  -fsanitize=address -fno-sanitize-recover=all -Wall -Wextra \
	  -Wno-unused-parameter

$(BUILD)/luks.key: lukstest.mk
	@mkdir -p $(BUILD)
	python3 -c 'import hashlib, sys; \
	  sys.stdout.buffer.write(hashlib.sha512(b"KAM volume key").digest())' > $@

# What the open disk leaves in memory while KAM reads it.
$(BUILD)/luks.open: $(BUILD)/cryptimg $(BUILD)/luks.key
	$(BUILD)/cryptimg - $(BUILD)/luks.key - $@

$(BUILD)/luks_empty.img: tests/images/luks2-boot.img.xz
	@mkdir -p $(BUILD)
	xz -dc $< > $@

$(BUILD)/luks_plain.img: $(BUILD)/luks_empty.img $(BUILD)/cryptimg \
  $(BUILD)/luks.key
	$(BUILD)/cryptimg $< $(BUILD)/luks.key $(LUKS_DATA) $@

# $(call luks_fill,OUT,NAME=FILE...)
luks_fill = python3 -B tests/fill_image.py $(BUILD)/luks_plain.img $(1).plain \
	  $(2) && \
	$(BUILD)/cryptimg $(BUILD)/luks_empty.img $(BUILD)/luks.key $(LUKS_DATA) \
	  $(1) $(1).plain && rm -f $(1).plain

$(BUILD)/fs_luks_%.img: $(BUILD)/luks_plain.img $(BUILD)/vmlinuz-%.bin \
  $(BUILD)/kernel-%.elf
	$(call luks_fill,$@,vmlinuz=$(BUILD)/vmlinuz-$*.bin \
	  KERNEL.ELF=$(BUILD)/kernel-$*.elf)

LUKS_ENTRIES := '[linux]' 'label Linux on an encrypted disk' \
	  'volume $(FS_UUID)' 'path /vmlinuz' 'initrd /initrd.img' \
	  'cmdline kam-test console=ttyS0' \
	  '[kernel]' 'label Kernel on an encrypted disk' \
	  'volume $(FS_UUID)' 'path /KAM/KERNEL.ELF'

$(BUILD)/testcfg-luks.ini: lukstest.mk
	@mkdir -p $(BUILD)
	printf '%s\n' 'timeout 5' $(LUKS_ENTRIES) > $@

$(BUILD)/testcfg-luksfirst.ini: lukstest.mk
	@mkdir -p $(BUILD)
	printf '%s\n' 'timeout 5' 'unlock $(LUKS_UUID)' $(LUKS_ENTRIES) > $@

# $(call luks_ram,NAME): the RAM of the guest
luks_ram = -m 256 -object \
	  memory-backend-file,id=ram,size=256M,mem-path=$(BUILD)/$(1).ram,share=on
LUKS_QEMU_x64 = $(FS_QEMU_x64) -machine memory-backend=ram
LUKS_QEMU_aa64 = $(subst -M virt,-M virt$(COMMA)memory-backend=ram,$(FS_QEMU_aa64))
LUKS_QEMU_bios = qemu-system-x86_64 -nographic -net none \
	  -machine memory-backend=ram
COMMA := ,

# $(call luks_boot,ARCH,NAME,DISK,STEPS): the log is test_luks_ARCH_NAME.log
luks_boot = rm -f $(BUILD)/luks_$(1).ram && \
	python3 tools/expect_boot.py $(BUILD)/test_luks_$(1)_$(2).log 120 $(4) -- \
	  $(LUKS_QEMU_$(1)) $(call luks_ram,luks_$(1)) \
	  -drive format=raw,file=$(3)
# $(call luks_secrets,ARCH,has|lacks)
luks_secrets = python3 tests/ramcheck.py $(BUILD)/luks_$(1).ram $(2) \
	  'the open key'=$(BUILD)/luks.open
luks_no_key = $(call luks_secrets,$(1),lacks) 'the volume key'=$(BUILD)/luks.key

LUKS_ASK := 'Passphrase for my disk'
LUKS_OPEN := $(LUKS_ASK) '$(LUKS_PASS)\r' 'encrypted disk: open'
# The menu line of the disk is the third one.
LUKS_MENU := 'Open the encrypted disk my disk' '3' $(LUKS_OPEN) ''

# $(call luks_esp,ARCH,CONFIG)
define luks_esp
	python3 tools/mkesp.py --out $(BUILD)/esp_$(2)_$(1).img --force \
	  --$(1) $(BUILD)/BOOT$(SB_ARCH_$(1)).EFI --startup-nsh --sectors 32768 \
	  --extra $(BUILD)/testcfg-$(2).ini:KAM/KAM.INI
	python3 tools/addpart.py $(BUILD)/esp_$(2)_$(1).img $(BUILD)/fs_luks_$(1).img

endef

# A Linux system whose /boot is an encrypted disk of its own, as large as the
# data of the disk that cryptsetup made. KAM starts from another disk.
$(BUILD)/luks_boot_%.img: $(BUILD)/luks_empty.img $(BUILD)/cryptimg \
  $(BUILD)/luks.key $(BUILD)/vmlinuz-%.bin $(BUILD)/test_initrd.img
	printf '%s\n' 'title Linux with an encrypted boot' 'linux /vmlinuz' \
	  'initrd /initrd.img' 'options kam-test console=ttyS0' \
	  > $(BUILD)/luks_boot_$*.conf
	python3 tools/mkesp.py --out $@.plain --force --superfloppy \
	  --sectors 28672 --extra $(BUILD)/vmlinuz-$*.bin:VMLINUZ \
	  --extra $(BUILD)/test_initrd.img:INITRD.IMG \
	  --extra $(BUILD)/luks_boot_$*.conf:loader/entries/kam.conf
	$(BUILD)/cryptimg $(BUILD)/luks_empty.img $(BUILD)/luks.key \
	  $(LUKS_DATA) $@ $@.plain && rm -f $@.plain

$(BUILD)/testcfg-luksboot.ini: lukstest.mk
	@mkdir -p $(BUILD)
	printf '%s\n' 'timeout 5' 'unlock $(LUKS_UUID)' > $@

test-luks-x64 test-luks-aa64: test-luks-%: uefi-% $(BUILD)/fs_luks_%.img \
  $(BUILD)/luks.open $(BUILD)/testcfg-luks.ini $(BUILD)/testcfg-luksfirst.ini \
  $(BUILD)/luks_boot_%.img $(BUILD)/testcfg-luksboot.ini
	$(call luks_esp,$*,luks)
	$(call luks_esp,$*,luksfirst)
	$(call luks_boot,$*,first,$(BUILD)/esp_luksfirst_$*.img,$(LUKS_ASK) \
	  'first\r' 'wrong passphrase' '' $(LUKS_OPEN) '' 'Booting 1 in' '' \
	  KAM-LINUX-OK)
	! grep -a -q "$(LUKS_PASS)" $(BUILD)/test_luks_$*_first.log
	$(call luks_boot,$*,skip,$(BUILD)/esp_luksfirst_$*.img,$(LUKS_ASK) '\e' \
	  'Open the encrypted disk my disk' '1' 'volume unavailable')
	$(call luks_boot,$*,open,$(BUILD)/esp_luks_$*.img,$(LUKS_MENU) \
	  'KAM: the encrypted disk is open')
	$(call luks_secrets,$*,has)
	$(call luks_boot,$*,menu,$(BUILD)/esp_luks_$*.img,$(LUKS_MENU) \
	  'KAM: the encrypted disk is open' '2' KAM-KERNEL-OK)
	$(call luks_no_key,$*)
	python3 tools/mkesp.py --out $(BUILD)/esp_luksboot_$*.img --force \
	  --$* $(BUILD)/BOOT$(SB_ARCH_$*).EFI --startup-nsh --sectors 32768 \
	  --extra $(BUILD)/testcfg-luksboot.ini:KAM/KAM.INI \
	  --extra $(BUILD)/kernel-$*.elf:KAM/KERNEL.ELF
	$(call luks_boot,$*,boot,$(BUILD)/esp_luksboot_$*.img \
	  -drive format=raw$(COMMA)file=$(BUILD)/luks_boot_$*.img,$(LUKS_OPEN) \
	  '' 'Booting 1 in' '' KAM-LINUX-OK)

# --- BIOS: the first disk has KAM.INI on FAT, the second one has it on the
# encrypted volume, which stage2 names.
$(BUILD)/testcfg-lukshome.ini: lukstest.mk
	@mkdir -p $(BUILD)
	printf '%s\n' 'timeout 3' 'default saved' '[kernel]' \
	  'label Kernel at home' 'path /KAM/KERNEL.ELF' > $@

$(BUILD)/fs_luks_bios.img: $(BUILD)/luks_plain.img $(BUILD)/bzimage.bin \
  $(BUILD)/kernel-x64.elf $(BUILD)/testcfg-lukshome.ini
	$(call luks_fill,$@,vmlinuz=$(BUILD)/bzimage.bin \
	  KERNEL.ELF=$(BUILD)/kernel-x64.elf KAM.INI=$(BUILD)/testcfg-lukshome.ini)

test-bios-luks: $(BIOS_PARTS) $(BUILD)/fs_luks_bios.img $(BUILD)/luks.open \
  $(BUILD)/testcfg-luks.ini
	$(call bios_disk,bios_luks,--extra $(BUILD)/testcfg-luks.ini:KAM/KAM.INI)
	python3 tools/addpart.py $(BUILD)/bios_luks.img $(BUILD)/fs_luks_bios.img
	$(call luks_boot,bios,open,$(BUILD)/bios_luks.img,$(LUKS_MENU) \
	  'KAM: the encrypted disk is open')
	$(call luks_secrets,bios,has) 'the typed keys'='keys:$(LUKS_PASS)'
	$(call luks_boot,bios,linux,$(BUILD)/bios_luks.img,$(LUKS_MENU) \
	  'KAM: the encrypted disk is open' '1' KAM-LINUX-OK)
	$(call luks_no_key,bios) 'the passphrase'='text:$(LUKS_PASS)' \
	  'the typed keys'='keys:$(LUKS_PASS)'
	$(call bios_disk,bios_lukshome,--extra $(BUILD)/kernel-x64.elf:KERNEL.ELF,\
	  --config-volume $(FS_UUID))
	python3 tools/addpart.py $(BUILD)/bios_lukshome.img $(BUILD)/fs_luks_bios.img
	cp $(BUILD)/bios_lukshome.img $(BUILD)/bios_lukshome.before
	$(call luks_boot,bios,home,$(BUILD)/bios_lukshome.img,$(LUKS_ASK) \
	  'first\r' 'wrong passphrase' '' $(LUKS_OPEN) '' 'Booting 1 in' '' \
	  KAM-KERNEL-OK)
	$(call luks_no_key,bios) 'the passphrase'='text:$(LUKS_PASS)' \
	  'the typed keys'='keys:$(LUKS_PASS)'
	$(call luks_boot,bios,wrong,$(BUILD)/bios_lukshome.img,$(LUKS_ASK) 'a\r' \
	  $(LUKS_ASK) 'b\r' $(LUKS_ASK) 'c\r' 'volume with KAM.INI is missing')
	! grep -a -q "KAM-KERNEL" $(BUILD)/test_luks_bios_wrong.log
	cmp $(BUILD)/bios_lukshome.img $(BUILD)/bios_lukshome.before

.PHONY: test-luks-x64 test-luks-aa64 test-bios-luks
