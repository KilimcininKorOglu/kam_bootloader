# Tests of the colors and the logo of the menu, included by the Makefile.
# The nearest colors of the text screen are blue, yellow, red and white.
THEME_LINES := 'timeout 60' 'background \#101890' 'text \#fff040' \
	  'selected_background \#b01010' 'selected_text \#f8f8f8' \
	  'logo \KAM\LOGO.BMP' \
	  '[linux]' 'label First' 'path \KAM\VMLINUZ' 'cmdline abc' \
	  '[linux]' 'label Second' 'path \KAM\VMLINUZ'

$(BUILD)/testcfg-theme.ini:
	@mkdir -p $(BUILD)
	printf '%s\n' $(THEME_LINES) > $@

# A green box of 200 x 60 pixels.
$(BUILD)/logo.bmp:
	@mkdir -p $(BUILD)
	python3 -c "import struct, sys; sys.stdout.buffer.write(b'BM' + \
	  struct.pack('<IIIIiiHHIIiiII', 36054, 0, 54, 40, 200, 60, 1, 24, 0, \
	  36000, 0, 0, 0, 0) + bytes((0x20, 0xC0, 0x30)) * 12000)" > $@

THEME_COLORS := 101890 fff040 b01010 f8f8f8
# Blue, yellow, red and white of the text screen. The VGA palette has 6 bits
# for each part, and QEMU turns 42 and 21 into a8 and 57.
THEME_NEAREST := 0000a8 ffff57 a80000 ffffff

# $(call theme_esp,ARCH,NAME,LOGO)
theme_esp = python3 tools/mkesp.py --out $(BUILD)/esp_$(2)_$(1).img --force \
	  --$(1) $(BUILD)/BOOT$(SB_ARCH_$(1)).EFI --startup-nsh --sectors 32768 \
	  --extra $(BUILD)/testcfg-theme.ini:KAM/KAM.INI \
	  --extra $(3):KAM/LOGO.BMP

# $(call theme_shot,ARCH,NAME,COLORS AND LOGO)
theme_shot = python3 tests/shot_menu.py $(BUILD)/test_$(2)_$(1).log \
	  $(THEME_WAIT_$(1)) $(3) -- $(BLS_QEMU_$(1)) \
	  -drive format=raw,file=$(BUILD)/esp_$(2)_$(1).img -display none \
	  -serial stdio -monitor none -net none

THEME_WAIT_x64 := 15
THEME_WAIT_aa64 := 45
# The virt machine has no keyboard of its own.
THEME_KEYS_aa64 := -device qemu-xhci -device usb-kbd

# A file that is no picture: the menu comes with its colors all the same.
test-theme-x64 test-theme-aa64: test-theme-%: uefi-% \
  $(BUILD)/testcfg-theme.ini $(BUILD)/logo.bmp
	$(call theme_esp,$*,theme,$(BUILD)/logo.bmp)
	$(call theme_shot,$*,theme,$(THEME_COLORS) 30c020 200x60)
	grep -a -q "1) First" $(BUILD)/test_theme_$*.log
	python3 tests/flicker.py $(BUILD)/test_flicker_$*.log $(THEME_WAIT_$*) \
	  400 $(THEME_COLORS) 30c020 -- $(BLS_QEMU_$*) $(THEME_KEYS_$*) \
	  -drive format=raw,file=$(BUILD)/esp_theme_$*.img -display none \
	  -serial stdio -monitor none -net none
	$(call theme_esp,$*,themebad,$(BUILD)/testcfg-theme.ini)
	$(call theme_shot,$*,themebad,$(THEME_COLORS))
	grep -a -q "the logo is no BMP" $(BUILD)/test_themebad_$*.log

test-bios-theme: $(BIOS_PARTS) $(BUILD)/testcfg-theme.ini $(BUILD)/logo.bmp
	$(call bios_disk,bios_theme,--extra $(BUILD)/testcfg-theme.ini:KAM/KAM.INI \
	  --extra $(BUILD)/logo.bmp:KAM/LOGO.BMP)
	python3 tests/shot_menu.py $(BUILD)/test_bios_theme.log 10 \
	  $(THEME_NEAREST) -- qemu-system-x86_64 \
	  -drive format=raw,file=$(BUILD)/bios_theme.img -display none \
	  -serial stdio -monitor none -net none
	python3 tests/vga_cursor.py $(BUILD)/test_bios_cursor.log 10 -- \
	  qemu-system-x86_64 \
	  -drive format=raw,file=$(BUILD)/bios_theme.img -display none \
	  -serial stdio -monitor none -net none

.PHONY: test-theme-x64 test-theme-aa64 test-bios-theme
