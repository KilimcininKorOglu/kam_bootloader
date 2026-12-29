# Boot tests of the keyboard layouts, included by the Makefile. QEMU presses
# keys by their place on a US keyboard, and the disk is one of cryptsetup with
# the second passphrase of tests/test_fs.py: s with cedilla, "ifre two".
KEYS_TRQ_ALL := \[semicolon]\[apostrophe]\[f]\[r]\[e]\[spc]\[t]\[w]\[o]\[ret]
KEYS_TRF_ALL := \[apostrophe]\[s]\[q]\[u]\[d]\[spc]\[h]\[bracket_right]\[t]\[ret]
# "first pass" on a Turkish F keyboard
KEYS_FIRST_TRF := \[q]\[s]\[u]\[m]\[h]\[spc]\[p]\[f]\[m]\[m]\[ret]
KEYS_MENU := 'Open the encrypted disk' '1'
KEYS_OPEN := 'encrypted disk: open'
# The password "i@{A" on a Turkish Q keyboard: AltGr and Caps Lock.
KEYS_PASS := \[apostrophe]\[alt_r+q]\[alt_r+7]\[caps_lock]\[a]\[caps_lock]\[ret]

# A virtual ARM computer has no keyboard of its own.
KEYS_QEMU_x64 = $(FS_QEMU_x64)
KEYS_QEMU_aa64 = $(FS_QEMU_aa64) -device qemu-xhci -device usb-kbd
KEYS_QEMU_bios = qemu-system-x86_64 -nographic -net none

$(BUILD)/luks_keys.img: tests/images/luks2.img.xz
	@mkdir -p $(BUILD)
	xz -dc $< > $@

$(BUILD)/testcfg-keys.ini: keytest.mk
	@mkdir -p $(BUILD)
	printf '%s\n' 'timeout 5' 'keyboard trq' > $@

$(BUILD)/testcfg-nokeys.ini: keytest.mk
	@mkdir -p $(BUILD)
	printf '%s\n' 'timeout 5' > $@

$(BUILD)/testcfg-keyspwd.ini: keytest.mk tools/mkpasswd.py
	@mkdir -p $(BUILD)
	python3 tools/mkpasswd.py --password 'i@{A' --salt KAMTESTSALT \
	  --timeout 5 > $@
	printf '%s\n' 'keyboard trq' '[kernel]' 'label Locked' \
	  'path /KAM/KERNEL.ELF' >> $@

# $(call keys_boot,ARCH,NAME,DISKS,STEPS): the log is test_keys_ARCH_NAME.log
keys_boot = python3 tools/expect_boot.py $(BUILD)/test_keys_$(1)_$(2).log 90 \
	  $(4) -- $(KEYS_QEMU_$(1)) -snapshot $(3)

# The steps are the same on every path: DISKS of a configuration are
# $(call keys_disks_ARCH,CONFIG).
define keys_steps
	$(call keys_boot,$(1),ini,$(call keys_disks_$(1),keys),$(KEYS_MENU) \
	  'Keyboard: Turkish Q' '$(KEYS_TRQ_ALL)' $(KEYS_OPEN))
	$(call keys_boot,$(1),tab,$(call keys_disks_$(1),nokeys),$(KEYS_MENU) \
	  'Keyboard: US' '\[semicolon]\[tab]' 'Keyboard: Turkish Q' '\[tab]' \
	  'Keyboard: Turkish F' '$(KEYS_TRF_ALL)' $(KEYS_OPEN))
	$(call keys_boot,$(1),us,$(call keys_disks_$(1),nokeys),$(KEYS_MENU) \
	  'Keyboard: US' '$(KEYS_TRQ_ALL)' 'wrong passphrase')
	$(call keys_boot,$(1),pwd,$(call keys_disks_$(1),keyspwd),'Booting 1 in' '1' \
	  'Password: ' '\[apostrophe]\[q]\[7]\[a]\[ret]' 'wrong password' '' \
	  'Password: ' '$(KEYS_PASS)' KAM-KERNEL-OK)

endef

keys_disks_x64 = -drive format=raw,file=$(BUILD)/esp_$(1)_x64.img \
	  -drive format=raw,file=$(BUILD)/luks_keys.img
keys_disks_aa64 = -drive format=raw,file=$(BUILD)/esp_$(1)_aa64.img \
	  -drive format=raw,file=$(BUILD)/luks_keys.img
keys_disks_bios = -drive format=raw,file=$(BUILD)/bios_$(1).img

# $(call keys_esp,ARCH,CONFIG)
define keys_esp
	python3 tools/mkesp.py --out $(BUILD)/esp_$(2)_$(1).img --force \
	  --$(1) $(BUILD)/BOOT$(SB_ARCH_$(1)).EFI --startup-nsh --sectors 32768 \
	  $(if $(filter keyspwd,$(2)),--extra $(BUILD)/kernel-$(1).elf:KAM/KERNEL.ELF) \
	  --extra $(BUILD)/testcfg-$(2).ini:KAM/KAM.INI

endef

KEYS_CONFIGS := keys nokeys keyspwd
KEYS_PARTS := $(BUILD)/luks_keys.img $(KEYS_CONFIGS:%=$(BUILD)/testcfg-%.ini)

# On UEFI a serial line sends characters, so the layout does not count there.
test-keys-x64 test-keys-aa64: test-keys-%: uefi-% kernel-% $(KEYS_PARTS)
	$(foreach c,$(KEYS_CONFIGS),$(call keys_esp,$*,$(c)))
	$(call keys_steps,$*)
	$(call keys_boot,$*,serial,$(call keys_disks_$*,keys),$(KEYS_MENU) \
	  'Keyboard: Turkish Q' 'first pass\r' $(KEYS_OPEN))

# $(call keys_bios,CONFIG)
define keys_bios
	$(call bios_disk,bios_$(1),--extra $(BUILD)/testcfg-$(1).ini:KAM/KAM.INI \
	  $(if $(filter keyspwd,$(1)),--extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF))
	python3 tools/addpart.py $(BUILD)/bios_$(1).img $(BUILD)/luks_keys.img

endef

# The last disk has KAM.INI on the encrypted volume, so its layout is in the
# boot code. The cursor keys choose the second entry of a menu.
test-bios-keys: $(BIOS_PARTS) $(KEYS_PARTS) $(BUILD)/fs_luks_bios.img
	$(foreach c,$(KEYS_CONFIGS),$(call keys_bios,$(c)))
	$(call keys_steps,bios)
	$(call bios_disk,bios_keyshome,--extra $(BUILD)/kernel-x64.elf:KERNEL.ELF,\
	  --config-volume $(FS_UUID) --keyboard trf)
	python3 tools/addpart.py $(BUILD)/bios_keyshome.img $(BUILD)/fs_luks_bios.img
	$(call keys_boot,bios,home,$(call keys_disks_bios,keyshome), \
	  'Keyboard: Turkish F' '$(KEYS_FIRST_TRF)' $(KEYS_OPEN) '' \
	  'Booting 1 in' '' KAM-KERNEL-OK)
	$(call keys_boot,bios,cursor,$(call keys_disks_bios,keyspwd), \
	  'Booting 1 in' '\[end]\[home]\[down]\[up]\[down]\[ret]' \
	  'Passphrase for')

.PHONY: test-keys-x64 test-keys-aa64 test-bios-keys
