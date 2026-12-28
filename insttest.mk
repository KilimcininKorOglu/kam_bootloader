# Tests of KAM on the disk of an installed system, included by the Makefile.

# --- The ESP of a Linux system with KAM in a directory of its own, next to
# a copy of shim. Only the programs that lead to another system are in the
# menu: the shim of the distribution, but neither the one that starts KAM
# nor the helpers of shim, which change the boot entries of the firmware.
$(BUILD)/startup-kam.nsh:
	@mkdir -p $(BUILD)
	printf '%s\r\n' 'fs0:\EFI\KAM\grubx64.efi' > $@

$(BUILD)/esp_installed.img: uefi-x64 hello-x64 $(BUILD)/HELLO2X64.EFI \
  $(BUILD)/startup-kam.nsh
	python3 tools/mkesp.py --out $@ --force --sectors 32768 \
	  --extra $(BUILD)/startup-kam.nsh:STARTUP.NSH \
	  --extra $(BUILD)/BOOTX64.EFI:EFI/KAM/grubx64.efi \
	  --extra $(BUILD)/HELLOX64.EFI:EFI/KAM/shimx64.efi \
	  --extra $(BUILD)/HELLOX64.EFI:EFI/KAM/mmx64.efi \
	  --extra $(BUILD)/HELLOX64.EFI:EFI/debian/fbx64.efi \
	  --extra $(BUILD)/HELLO2X64.EFI:EFI/debian/shimx64.efi

test-installed-x64: $(BUILD)/esp_installed.img
	python3 tools/expect_boot.py $(BUILD)/test_installed_x64.log 90 \
	  'Booting 1 in' '1' 'KAM-HELLO2' -- $(BLS_QEMU_x64) \
	  -drive format=raw,file=$(BUILD)/esp_installed.img -nographic -net none
	! grep -a -q -i -e "2) " -e "fbx64" $(BUILD)/test_installed_x64.log

.PHONY: test-installed-x64
