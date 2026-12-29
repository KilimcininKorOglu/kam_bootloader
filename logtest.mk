# Tests of the boot log on the disk, included by the Makefile.

# The empty log that the images bring, so that KAM never has to make the file
# there. install/kam-install writes the same.
$(BUILD)/bootlog.new:
	@mkdir -p $(BUILD)
	dd if=/dev/zero bs=8192 count=1 2>/dev/null | tr '\0' '\n' > $@

# What a KAM up to version 0.4 left: a file as long as its text.
$(BUILD)/bootlog.old:
	@mkdir -p $(BUILD)
	printf 'KAM-OLD-LOG\n' > $@

# $(call log_boot,ARCH,NAME,KEYS,LAST TEXT)
log_boot = python3 tools/expect_boot.py $(BUILD)/test_bootlog_$(1)_$(2).log 120 \
	  'Booting 1 in' '$(3)' '$(4)' -- $(BLS_QEMU_$(1)) \
	  -drive format=raw,file=$(BUILD)/esp_bootlog_$(1).img -nographic -net none

# The first start brings the old file to its size. The second one has a
# shorter log: nothing of the first may stay, and the file may not move.
test-bootlog-x64 test-bootlog-aa64: test-bootlog-%: uefi-% kernel-% hello-% \
  $(BUILD)/bootlog.old
	python3 tools/mkesp.py --out $(BUILD)/esp_bootlog_$*.img --force \
	  --$* $(BUILD)/BOOT$(SB_ARCH_$*).EFI --startup-nsh --sectors 32768 \
	  --extra $(BUILD)/kernel-$*.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/HELLO$(SB_ARCH_$*).EFI:KAM/HELLO.EFI \
	  --extra $(BUILD)/bootlog.old:KAM/BOOT.LOG
	$(call log_boot,$*,long,1,KAM-KERNEL-OK)
	python3 tests/log_check.py $(BUILD)/esp_bootlog_$*.img
	python3 tools/fatread.py $(BUILD)/esp_bootlog_$*.img KAM/BOOT.LOG \
	  > $(BUILD)/bootlog_$*.long
	grep -q "exiting boot services" $(BUILD)/bootlog_$*.long
	! grep -q "KAM-OLD-LOG" $(BUILD)/bootlog_$*.long
	cp $(BUILD)/esp_bootlog_$*.img $(BUILD)/esp_bootlog_$*.before
	$(call log_boot,$*,short,2,chainload returned)
	python3 tests/log_check.py $(BUILD)/esp_bootlog_$*.img \
	  $(BUILD)/esp_bootlog_$*.before
	python3 tools/fatread.py $(BUILD)/esp_bootlog_$*.img KAM/BOOT.LOG \
	  > $(BUILD)/bootlog_$*.short
	grep -q "chainload returned" $(BUILD)/bootlog_$*.short
	! grep -q "exiting boot services" $(BUILD)/bootlog_$*.short

.PHONY: test-bootlog-x64 test-bootlog-aa64
