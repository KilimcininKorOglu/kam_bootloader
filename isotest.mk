# Tests of Linux live systems on an ISO file, included by the Makefile. The
# ISO comes from xorriso (tests/mkisofixtures.sh), its menu from here: the
# language of loopback.cfg as distributions use it. Only the second entry
# gives the Linux fixture what it wants, so a start proves "default" too.
$(BUILD)/loopback.cfg: isotest.mk
	@mkdir -p $(BUILD)
	printf '%s\n' 'set default="1"' 'if [ "$${grub_platform}" == "efi" ]; then' \
	  '    name="UEFI"' 'else' '    name="BIOS"' 'fi' \
	  'menuentry "Broken live system" --class kam {' \
	  '    linux /live/vmlinuz wrong $${iso_path}' \
	  '    initrd /live/initrd.img' '}' \
	  "menuentry \"KAM live system (\$${name})\" --id 'kam' {" \
	  '    set gfxpayload=keep' \
	  '    linux ($$root)/live/vmlinuz kam-test console=ttyS0 iso-scan/filename=$${iso_path} kam-last' \
	  '    initrd ($$root)/live/initrd.img' '}' \
	  'submenu "Other ways" {' '    menuentry "Without its ISO" {' \
	  '        linux /live/vmlinuz kam-test console=ttyS0' \
	  '        initrd /live/initrd.img' '    }' \
	  '    menuentry "Firmware" { fwsetup; }' '}' > $@

# $(call live_iso,OUT,KERNEL,EFI=FILE): the last one is optional
live_iso = python3 -B tests/fill_image.py tests/images/iso-live.img.xz $(1) \
	  vmlinuz=$(2) loopback.cfg=$(BUILD)/loopback.cfg $(3)

LIVE_ENTRY := '[iso]' 'label Live system' 'volume $(EXT_UUID)' \
	  'path /iso/live.iso'

$(BUILD)/testcfg-live.ini: isotest.mk
	@mkdir -p $(BUILD)
	printf '%s\n' 'timeout 5' 'default saved' $(LIVE_ENTRY) \
	  '[iso]' 'label No live system' 'path \KAM\TEST.ISO' > $@

$(BUILD)/testcfg-livepwd.ini: isotest.mk
	@mkdir -p $(BUILD)
	python3 tools/mkpasswd.py --password kamboot --salt KAMTESTSALT --timeout 5 > $@
	printf '%s\n' $(LIVE_ENTRY) >> $@

# $(call live_volume,OUT,KERNEL): ext4 with the ISO
live_volume = rm -rf $(1).tree && mkdir -p $(1).tree/iso && \
	$(call live_iso,$(1).tree/iso/live.iso,$(2)) && \
	$(MKE2FS) -q -F -t ext4 -U $(EXT_UUID) -d $(1).tree $(1) 16M && \
	rm -rf $(1).tree

# Nobody is there: both countdowns run out. The next start remembers the ISO.
LIVE_ALONE := 'Booting 1 in' '' 'Booting 2 in' '' 'KAM-LINUX-OK'
# The options with the place of the ISO are in the editor.
LIVE_EDIT := 'Booting 1 in' '1' 'Booting 2 in' 'e' \
	  'iso-scan/filename=/iso/live.iso' '\r' 'KAM-LINUX-OK'
# The first entry gets the options that are wrong.
LIVE_OTHER := 'Booting 1 in' '1' 'Booting 2 in' '1' 'KAM-LINUX bad command line'
# Esc leads back to the main menu, and that locks again.
LIVE_PWD := 'Booting 1 in' '1' 'Password: ' 'kamboot\r' 'Booting 2 in' '\e' \
	  'Select an entry' '1' 'Password: ' 'kamboot\r' 'Booting 2 in' '\r' \
	  'KAM-LINUX-OK'
LIVE_DENY := 'Booting 1 in' '1' 'Password: ' 'a\r' 'Password: ' 'b\r' \
	  'Password: ' 'c\r' 'access denied'

# --- UEFI
# $(call live_esp,ARCH,NAME)
live_esp = python3 tools/mkesp.py --out $(BUILD)/esp_$(2)_$(1).img --force \
	  --$(1) $(BUILD)/BOOT$(SB_ARCH_$(1)).EFI --startup-nsh --sectors 32768 \
	  --extra $(BUILD)/test.iso:KAM/TEST.ISO \
	  --extra $(BUILD)/state.new:KAM/STATE \
	  --extra $(BUILD)/testcfg-$(2).ini:KAM/KAM.INI && \
	python3 tools/addpart.py $(BUILD)/esp_$(2)_$(1).img $(BUILD)/live_$(1).img

# $(call live_boot,ARCH,IMAGE,LOG,STEPS)
live_boot = python3 tools/expect_boot.py $(BUILD)/test_live_$(1)_$(3).log 120 \
	  $(4) -- $(BLS_QEMU_$(1)) \
	  -drive format=raw,file=$(BUILD)/esp_$(2)_$(1).img -nographic -net none

test-live-x64 test-live-aa64: test-live-%: uefi-% $(BUILD)/vmlinuz-%.bin \
  $(BUILD)/loopback.cfg $(BUILD)/testcfg-live.ini $(BUILD)/testcfg-livepwd.ini \
  $(BUILD)/state.new testiso
	$(call live_volume,$(BUILD)/live_$*.img,$(BUILD)/vmlinuz-$*.bin)
	$(call live_esp,$*,live)
	$(call live_boot,$*,live,alone,$(LIVE_ALONE))
	! grep -a -q "MB into RAM" $(BUILD)/test_live_$*_alone.log
	grep -a -q -F "KAM live system (UEFI)" $(BUILD)/test_live_$*_alone.log
	! grep -a -q "Without its ISO" $(BUILD)/test_live_$*_alone.log
	$(call live_boot,$*,live,edit,$(LIVE_EDIT))
	grep -a -q -F "[last] Live system" $(BUILD)/test_live_$*_edit.log
	$(call live_boot,$*,live,other,$(LIVE_OTHER))
	$(call live_esp,$*,livepwd)
	$(call live_boot,$*,livepwd,pwd,$(LIVE_PWD))
	$(call live_boot,$*,livepwd,deny,$(LIVE_DENY))
	! grep -a -q "KAM live system" $(BUILD)/test_live_$*_deny.log

# The ISO lies on the FAT volume that the firmware reads, without a KAM.INI.
test-livefat-x64 test-livefat-aa64: test-livefat-%: uefi-% \
  $(BUILD)/vmlinuz-%.bin $(BUILD)/loopback.cfg
	$(call live_iso,$(BUILD)/livefat_$*.iso,$(BUILD)/vmlinuz-$*.bin)
	python3 tools/mkesp.py --out $(BUILD)/esp_livefat_$*.img --force \
	  --$* $(BUILD)/BOOT$(SB_ARCH_$*).EFI --startup-nsh --sectors 32768 \
	  --extra $(BUILD)/livefat_$*.iso:LIVE.ISO
	$(call live_boot,$*,livefat,fat,'Booting 1 in' '1' 'Booting 2 in' 'e' \
	  'iso-scan/filename=/LIVE.ISO' '\r' 'KAM-LINUX-OK')

# --- BIOS. An ISO without a menu cannot start there: KAM says so.
bios_live = python3 tools/expect_boot.py $(BUILD)/test_bios_$(1)_$(2).log 60 \
	  $(3) -- qemu-system-x86_64 -drive format=raw,file=$(BUILD)/bios_$(1).img \
	  -nographic -net none

test-bios-live: $(BIOS_PARTS) $(BUILD)/bzimage.bin $(BUILD)/loopback.cfg \
  $(BUILD)/testcfg-live.ini $(BUILD)/testcfg-livepwd.ini $(BUILD)/state.new \
  testiso
	$(call live_volume,$(BUILD)/live_bios.img,$(BUILD)/bzimage.bin)
	for name in live livepwd; do \
	  $(call bios_disk,bios_$$name,--extra $(BUILD)/test.iso:KAM/TEST.ISO \
	    --extra $(BUILD)/state.new:KAM/STATE \
	    --extra $(BUILD)/testcfg-$$name.ini:KAM/KAM.INI) && \
	  python3 tools/addpart.py $(BUILD)/bios_$$name.img \
	    $(BUILD)/live_bios.img || exit 1; done
	$(call bios_live,live,alone,$(LIVE_ALONE))
	grep -a -q -F "KAM live system (BIOS)" $(BUILD)/test_bios_live_alone.log
	$(call bios_live,live,edit,$(LIVE_EDIT))
	grep -a -q -F "[last] Live system" $(BUILD)/test_bios_live_edit.log
	$(call bios_live,live,other,$(LIVE_OTHER))
	$(call bios_live,live,none,'Booting 1 in' '2' 'has no menu for a start')
	$(call bios_live,livepwd,pwd,$(LIVE_PWD))
	$(call bios_live,livepwd,deny,$(LIVE_DENY))
	! grep -a -q "KAM live system" $(BUILD)/test_bios_livepwd_deny.log

# --- A real ISO, not in test-all: the file is yours, for example
#   make test-live-real-x64 ISO=ubuntu-26.04.1-desktop-amd64.iso EXPECT=login:
# LIVE_KEYS are the steps in the menu of the ISO, LIVE_FS takes the file.
ISO ?= live.iso
EXPECT ?= login:
LIVE_KEYS ?= 'Booting' 'e' 'Enter: start' ' console=ttyS0\r'
LIVE_MEM ?= 2500
$(BUILD)/testcfg-livereal.ini:
	@mkdir -p $(BUILD)
	printf '%s\n' 'timeout 5' $(LIVE_ENTRY) > $@

live_real_volume = rm -rf $(BUILD)/live_real && mkdir -p $(BUILD)/live_real/iso && \
	ln "$(ISO)" $(BUILD)/live_real/iso/live.iso && \
	$(MKE2FS) -q -F -t ext4 -U $(EXT_UUID) -d $(BUILD)/live_real \
	  $(BUILD)/live_real.img \
	  $$(( $$(wc -c < "$(ISO)") / 1048576 * 11 / 10 + 100 ))M && \
	rm -rf $(BUILD)/live_real

test-live-real-x64: uefi-x64 $(BUILD)/testcfg-livereal.ini
	$(live_real_volume)
	python3 tools/mkesp.py --out $(BUILD)/esp_livereal_x64.img --force \
	  --x64 $(BUILD)/BOOTX64.EFI --startup-nsh --sectors 32768 \
	  --extra $(BUILD)/testcfg-livereal.ini:KAM/KAM.INI
	python3 tools/expect_boot.py $(BUILD)/test_live_real_x64.log 1200 \
	  'Booting 1 in' '1' $(LIVE_KEYS) '$(EXPECT)' -- \
	  qemu-system-x86_64 -M q35 -cpu max -m $(LIVE_MEM) -smp 2 \
	  -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_livereal_x64.img \
	  -drive if=virtio,format=raw,file=$(BUILD)/live_real.img \
	  -nographic -net none

test-live-real-bios: $(BIOS_PARTS) $(BUILD)/testcfg-livereal.ini
	$(live_real_volume)
	$(call bios_disk,bios_livereal,\
	  --extra $(BUILD)/testcfg-livereal.ini:KAM/KAM.INI)
	python3 tools/addpart.py $(BUILD)/bios_livereal.img $(BUILD)/live_real.img
	python3 tools/expect_boot.py $(BUILD)/test_live_real_bios.log 1200 \
	  'Booting 1 in' '1' $(LIVE_KEYS) '$(EXPECT)' -- \
	  qemu-system-x86_64 -cpu max -m $(LIVE_MEM) -smp 2 \
	  -drive if=virtio,format=raw,file=$(BUILD)/bios_livereal.img \
	  -nographic -net none

.PHONY: test-live-x64 test-live-aa64 test-livefat-x64 test-livefat-aa64 \
  test-bios-live test-live-real-x64 test-live-real-bios
