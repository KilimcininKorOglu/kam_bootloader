# Tests of the remembered entry and of the recovery entries, included by the
# Makefile. "Broken" starts with a command line that the Linux fixture
# refuses, "Good" with the right one. The recovery entry of "Broken" ends in
# kam-last, which the fixture accepts.
STATE_ENTRIES := 'recovery kam-last' \
	  '[linux]' 'label Broken' 'path \KAM\VMLINUZ' \
	  'initrd \KAM\INITRD.IMG' 'cmdline kam-test console=ttyS0 wrong quiet' \
	  '[linux]' 'label Good' 'path \KAM\VMLINUZ' \
	  'initrd \KAM\INITRD.IMG' 'cmdline kam-test console=ttyS0' \
	  '[linux]' 'label Gone' 'path \KAM\GONE'

$(BUILD)/testcfg-state.ini:
	@mkdir -p $(BUILD)
	printf '%s\n' 'timeout 5' 'default saved' $(STATE_ENTRIES) > $@

$(BUILD)/testcfg-statepwd.ini:
	@mkdir -p $(BUILD)
	python3 tools/mkpasswd.py --password kamboot --salt KAMTESTSALT --timeout 5 > $@
	printf '%s\n' $(STATE_ENTRIES) >> $@

# What install/kam-install writes, and a file of somebody else.
$(BUILD)/state.new:
	@mkdir -p $(BUILD)
	{ printf 'KAMSTATE'; dd if=/dev/zero bs=504 count=1 2>/dev/null; } > $@

$(BUILD)/state.other:
	@mkdir -p $(BUILD)
	dd if=/dev/zero of=$@ bs=512 count=1 2>/dev/null

# The recovery menu is the last item: Up from the first item, Enter to open
# it, Enter to start its first entry.
STATE_GOOD := 'Booting 1 in' '2' 'KAM-LINUX-OK'
STATE_AGAIN := 'Booting 2 in' '' 'KAM-LINUX-OK'
STATE_BROKEN := 'Booting 2 in' '1' 'KAM-LINUX bad command line'
STATE_RECOVERY := 'Booting 1 in' '\u\r' 'Recovery' '\r' 'KAM-LINUX-OK'

# --- UEFI
# $(call state_boot,ARCH,NAME,STEPS)
state_boot = python3 tools/expect_boot.py $(BUILD)/test_state_$(1)_$(2).log 120 \
	  $(3) -- $(BLS_QEMU_$(1)) \
	  -drive format=raw,file=$(BUILD)/esp_state_$(1).img -nographic -net none

test-state-x64 test-state-aa64: test-state-%: uefi-% $(BUILD)/vmlinuz-%.bin \
  $(BUILD)/test_initrd.img $(BUILD)/testcfg-state.ini $(BUILD)/state.new
	python3 tools/mkesp.py --out $(BUILD)/esp_state_$*.img --force \
	  --$* $(BUILD)/BOOT$(SB_ARCH_$*).EFI --startup-nsh --sectors 32768 \
	  --extra $(BUILD)/vmlinuz-$*.bin:KAM/VMLINUZ \
	  --extra $(BUILD)/test_initrd.img:KAM/INITRD.IMG \
	  --extra $(BUILD)/testcfg-state.ini:KAM/KAM.INI \
	  --extra $(BUILD)/state.new:KAM/STATE
	$(call state_boot,$*,good,$(STATE_GOOD))
	$(call state_boot,$*,again,$(STATE_AGAIN))
	grep -a -q -F "[last] Good" $(BUILD)/test_state_$*_again.log
	$(call state_boot,$*,broken,$(STATE_BROKEN))
	python3 tools/fatread.py $(BUILD)/esp_state_$*.img KAM/STATE \
	  > $(BUILD)/state_$*.before
	$(call state_boot,$*,recovery,$(STATE_RECOVERY))
	grep -a -q -F "[last] Broken" $(BUILD)/test_state_$*_recovery.log
	grep -a -q -F "[previous] Good" $(BUILD)/test_state_$*_recovery.log
	python3 tools/fatread.py $(BUILD)/esp_state_$*.img KAM/STATE \
	  | cmp - $(BUILD)/state_$*.before

# A file that is not of KAM stays as it is. So does the state when the entry
# has no kernel file.
test-statedeny-x64 test-statedeny-aa64: test-statedeny-%: uefi-% \
  $(BUILD)/vmlinuz-%.bin $(BUILD)/test_initrd.img \
  $(BUILD)/testcfg-state.ini $(BUILD)/state.new $(BUILD)/state.other
	for name in new other; do \
	  python3 tools/mkesp.py --out $(BUILD)/esp_state$${name}_$*.img --force \
	    --$* $(BUILD)/BOOT$(SB_ARCH_$*).EFI --startup-nsh --sectors 32768 \
	    --extra $(BUILD)/vmlinuz-$*.bin:KAM/VMLINUZ \
	    --extra $(BUILD)/test_initrd.img:KAM/INITRD.IMG \
	    --extra $(BUILD)/testcfg-state.ini:KAM/KAM.INI \
	    --extra $(BUILD)/state.$$name:KAM/STATE || exit 1; done
	$(call state_file,$*,other,other,$(STATE_GOOD))
	$(call state_file,$*,new,gone,'Booting 1 in' '3' 'Linux kernel')

# $(call state_file,ARCH,IMAGE,NAME,STEPS): STATE is the same afterwards.
state_file = python3 tools/expect_boot.py $(BUILD)/test_state_$(1)_$(3).log 120 \
	  $(4) -- $(BLS_QEMU_$(1)) \
	  -drive format=raw,file=$(BUILD)/esp_state$(2)_$(1).img -nographic \
	  -net none && python3 tools/fatread.py \
	  $(BUILD)/esp_state$(2)_$(1).img KAM/STATE | cmp - $(BUILD)/state.$(2)

# --- BIOS
# $(call state_bios,IMAGE,NAME,STEPS)
state_bios = python3 tools/expect_boot.py $(BUILD)/test_state_bios_$(2).log 60 \
	  $(3) -- qemu-system-x86_64 \
	  -drive format=raw,file=$(BUILD)/$(1).img -nographic -net none

# $(call state_disk,NAME,CONFIG,STATE)
state_disk = $(call bios_disk,$(1),--extra $(BUILD)/bzimage.bin:KAM/VMLINUZ \
	  --extra $(BUILD)/test_initrd.img:KAM/INITRD.IMG \
	  --extra $(BUILD)/$(2):KAM/KAM.INI --extra $(BUILD)/$(3):KAM/STATE)

# Every start is compared with the drive before it: only the sector of STATE
# may change, and only when another entry starts.
# $(call state_steps,IMAGE,NAME,CHECK)
define state_steps
	cp $(BUILD)/$(1).img $(BUILD)/$(1).before
	$(call state_bios,$(1),$(2)_good,$(STATE_GOOD))
	python3 tests/state_check.py $(BUILD)/$(1).before $(BUILD)/$(1).img 1 $(3)
	cp $(BUILD)/$(1).img $(BUILD)/$(1).before
	$(call state_bios,$(1),$(2)_again,$(STATE_AGAIN))
	cmp $(BUILD)/$(1).before $(BUILD)/$(1).img
	grep -a -q -F "[last] Good" $(BUILD)/test_state_bios_$(2)_again.log
	$(call state_bios,$(1),$(2)_broken,$(STATE_BROKEN))
	python3 tests/state_check.py $(BUILD)/$(1).before $(BUILD)/$(1).img 1 $(3)
	cp $(BUILD)/$(1).img $(BUILD)/$(1).before
	$(call state_bios,$(1),$(2)_recovery,$(STATE_RECOVERY))
	cmp $(BUILD)/$(1).before $(BUILD)/$(1).img
	grep -a -q -F "[last] Broken" $(BUILD)/test_state_bios_$(2)_recovery.log
	grep -a -q -F "[previous] Good" $(BUILD)/test_state_bios_$(2)_recovery.log
endef

test-bios-state: $(BIOS_PARTS) $(BUILD)/bzimage.bin $(BUILD)/test_initrd.img \
  $(BUILD)/testcfg-state.ini $(BUILD)/state.new
	$(call state_disk,bios_state,testcfg-state.ini,state.new)
	$(call state_steps,bios_state,fat)

# KAM.INI and STATE in /boot/KAM of a Linux system on ext4. e2fsck looks at
# the file system after every write. After a crash KAM reads STATE, but the
# journal may hold the same block, so nothing is written.
test-bios-stateext: $(BIOS_PARTS) $(BUILD)/bzimage.bin \
  $(BUILD)/test_initrd.img $(BUILD)/testcfg-state.ini $(BUILD)/state.new
	rm -rf $(BUILD)/state.tree
	mkdir -p $(BUILD)/state.tree/KAM $(BUILD)/state.tree/boot/KAM
	cp $(BUILD)/bzimage.bin $(BUILD)/state.tree/KAM/VMLINUZ
	cp $(BUILD)/test_initrd.img $(BUILD)/state.tree/KAM/INITRD.IMG
	cp $(BUILD)/testcfg-state.ini $(BUILD)/state.tree/boot/KAM/KAM.INI
	cp $(BUILD)/state.new $(BUILD)/state.tree/boot/KAM/STATE
	$(MKE2FS) -q -F -t ext4 -L $(EXT_LABEL) -d $(BUILD)/state.tree \
	  $(BUILD)/ext_state.img 16M
	rm -rf $(BUILD)/state.tree
	$(call bios_disk,bios_stateext,--extra $(BUILD)/kernel-x64.elf:KERNEL.ELF,\
	  --config-volume $(EXT_LABEL))
	python3 tools/addpart.py $(BUILD)/bios_stateext.img $(BUILD)/ext_state.img
	$(call state_steps,bios_stateext,ext,$(dir $(MKE2FS))e2fsck)
	python3 tests/state_check.py --crash $(BUILD)/bios_stateext.img
	cp $(BUILD)/bios_stateext.img $(BUILD)/bios_stateext.before
	$(call state_bios,bios_stateext,ext_crash,$(STATE_GOOD))
	cmp $(BUILD)/bios_stateext.before $(BUILD)/bios_stateext.img
	grep -a -q -F "[last] Broken" $(BUILD)/test_state_bios_ext_crash.log

# No write without the password, and none into a file that is not of KAM.
test-bios-statedeny: $(BIOS_PARTS) $(BUILD)/bzimage.bin \
  $(BUILD)/test_initrd.img $(BUILD)/testcfg-state.ini \
  $(BUILD)/testcfg-statepwd.ini $(BUILD)/state.new $(BUILD)/state.other
	$(call state_disk,bios_statepwd,testcfg-statepwd.ini,state.new)
	cp $(BUILD)/bios_statepwd.img $(BUILD)/bios_statepwd.before
	$(call state_bios,bios_statepwd,allow,'Booting 1 in' '2' 'Password: ' \
	  'kamboot\r' 'KAM-LINUX-OK')
	python3 tests/state_check.py $(BUILD)/bios_statepwd.before \
	  $(BUILD)/bios_statepwd.img 1
	cp $(BUILD)/bios_statepwd.img $(BUILD)/bios_statepwd.before
	$(call state_bios,bios_statepwd,deny,'Booting 1 in' '1' 'Password: ' \
	  'a\r' 'Password: ' 'b\r' 'Password: ' 'c\r' 'access denied')
	cmp $(BUILD)/bios_statepwd.before $(BUILD)/bios_statepwd.img
	$(call state_disk,bios_stateother,testcfg-state.ini,state.other)
	cp $(BUILD)/bios_stateother.img $(BUILD)/bios_stateother.before
	$(call state_bios,bios_stateother,other,$(STATE_GOOD))
	cmp $(BUILD)/bios_stateother.before $(BUILD)/bios_stateother.img
	$(call state_disk,bios_stategone,testcfg-state.ini,state.new)
	cp $(BUILD)/bios_stategone.img $(BUILD)/bios_stategone.before
	$(call state_bios,bios_stategone,gone,'Booting 1 in' '3' 'KAM: ')
	cmp $(BUILD)/bios_stategone.before $(BUILD)/bios_stategone.img

.PHONY: test-statedeny-x64 test-statedeny-aa64 test-state-x64 test-state-aa64 test-bios-state test-bios-stateext \
  test-bios-statedeny
