# Tests of the command line editor in the menu, included by the Makefile.
# The Linux fixture refuses the stored command line: only the edited one can
# print KAM-LINUX-OK.
EDIT_ENTRY := '[linux]' 'label Broken line' 'path \KAM\VMLINUZ' \
	  'initrd \KAM\INITRD.IMG' 'cmdline kam-test console=ttyS0 wrong'

$(BUILD)/testcfg-edit.ini:
	@mkdir -p $(BUILD)
	printf '%s\n' 'timeout 5' $(EDIT_ENTRY) \
	  '[chain]' 'label Kernel in one file' 'path \KAM\ONEFILE.EFI' > $@

$(BUILD)/testcfg-editpwd.ini:
	@mkdir -p $(BUILD)
	python3 tools/mkpasswd.py --password kamboot --salt KAMTESTSALT --timeout 5 > $@
	printf '%s\n' $(EDIT_ENTRY) >> $@

# Append a word. Then: remove "wrong" and break and repair a word in the
# middle with the arrow keys.
EDIT_APPEND := 'Booting 1 in' 'e' 'Enter: start' ' kam-last\r' 'KAM-LINUX-OK'
EDIT_MIDDLE := 'Booting 1 in' 'e' 'Enter: start' \
	  '\b\b\b\b\b\b\<\<\<X\>\<\b\r' 'KAM-LINUX-OK'
# Esc keeps the stored line: it starts as it was.
EDIT_ESC := 'Booting 1 in' 'e' 'Enter: start' ' kam-last\e' \
	  'Select an entry' '1' 'KAM-LINUX bad command line'

# The password comes before the editor and counts for one start: Enter does
# not ask again, the way back to the menu does.
EDIT_PWD := 'Booting 1 in' 'e' 'Password: ' 'kamboot\r' 'Enter: start' \
	  ' kam-last\r' 'KAM-LINUX-OK'
EDIT_LOCK := 'Booting 1 in' 'e' 'Password: ' 'kamboot\r' 'Enter: start' \
	  '\e' 'Select an entry' '1' 'Password: ' 'kamboot\r' \
	  'KAM-LINUX bad command line'
EDIT_DENY := 'Booting 1 in' 'e' 'Password: ' 'a\r' 'Password: ' 'b\r' \
	  'Password: ' 'c\r' 'access denied'

# --- UEFI
$(BUILD)/esp_edit_%.img $(BUILD)/esp_editpwd_%.img: uefi-% \
  $(BUILD)/vmlinuz-%.bin $(BUILD)/test_initrd.img $(BUILD)/uki_%.efi \
  $(BUILD)/testcfg-edit.ini $(BUILD)/testcfg-editpwd.ini
	for name in edit editpwd; do \
	  python3 tools/mkesp.py --out $(BUILD)/esp_$${name}_$*.img --force \
	    --$* $(BUILD)/BOOT$(SB_ARCH_$*).EFI --startup-nsh --sectors 32768 \
	    --extra $(BUILD)/vmlinuz-$*.bin:KAM/VMLINUZ \
	    --extra $(BUILD)/test_initrd.img:KAM/INITRD.IMG \
	    --extra $(BUILD)/uki_$*.efi:KAM/ONEFILE.EFI \
	    --extra $(BUILD)/testcfg-$$name.ini:KAM/KAM.INI || exit 1; done

# $(call edit_boot,ARCH,NAME,IMAGE,STEPS)
edit_boot = python3 tools/expect_boot.py $(BUILD)/test_edit_$(1)_$(2).log 120 \
	  $(4) -- $(BLS_QEMU_$(1)) \
	  -drive format=raw,file=$(BUILD)/esp_$(3)_$(1).img -nographic -net none

test-edit-x64 test-edit-aa64: test-edit-%: $(BUILD)/esp_edit_%.img
	$(call edit_boot,$*,append,edit,$(EDIT_APPEND))
	$(call edit_boot,$*,middle,edit,$(EDIT_MIDDLE))
	$(call edit_boot,$*,esc,edit,$(EDIT_ESC))
	$(call edit_boot,$*,uki,edit,'Booting 1 in' '\de' 'Enter: start' \
	  ' kam-last\r' 'KAM-UKI-EDITED')

test-editpwd-x64 test-editpwd-aa64: test-editpwd-%: $(BUILD)/esp_editpwd_%.img
	$(call edit_boot,$*,pwd,editpwd,$(EDIT_PWD))
	$(call edit_boot,$*,lock,editpwd,$(EDIT_LOCK))
	$(call edit_boot,$*,deny,editpwd,$(EDIT_DENY))
	! grep -a -q -e "Enter: start" -e "KAM-LINUX" \
	  $(BUILD)/test_edit_$*_deny.log

# --- BIOS
# $(call edit_bios,NAME,IMAGE,STEPS)
edit_bios = python3 tools/expect_boot.py $(BUILD)/test_edit_bios_$(1).log 60 \
	  $(3) -- qemu-system-x86_64 \
	  -drive format=raw,file=$(BUILD)/$(2).img -nographic -net none

test-bios-edit: $(BIOS_PARTS) $(BUILD)/bzimage.bin $(BUILD)/test_initrd.img \
  $(BUILD)/testcfg-edit.ini $(BUILD)/testcfg-editpwd.ini
	$(call bios_linux,bios_edit,bzimage.bin,testcfg-edit.ini)
	$(call bios_linux,bios_editpwd,bzimage.bin,testcfg-editpwd.ini)
	$(call edit_bios,append,bios_edit,$(EDIT_APPEND))
	$(call edit_bios,middle,bios_edit,$(EDIT_MIDDLE))
	$(call edit_bios,esc,bios_edit,$(EDIT_ESC))
	$(call edit_bios,uki,bios_edit,'Booting 1 in' '\de' 'needs UEFI')
	$(call edit_bios,pwd,bios_editpwd,$(EDIT_PWD))
	$(call edit_bios,lock,bios_editpwd,$(EDIT_LOCK))
	$(call edit_bios,deny,bios_editpwd,$(EDIT_DENY))
	! grep -a -q -e "Enter: start" -e "KAM-LINUX" \
	  $(BUILD)/test_edit_bios_deny.log

.PHONY: test-edit-x64 test-edit-aa64 test-editpwd-x64 test-editpwd-aa64 \
  test-bios-edit
