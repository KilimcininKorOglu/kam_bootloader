# Tests of the entries that Linux systems write (UAPI.1 and UAPI.5),
# included by the Makefile. No image has a KAM.INI: a kernel update must
# reach the menu without a change to the settings of KAM.

$(BUILD)/uki_x64.o: src/uefi/uki.c $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	$(CC_X64) $(CFLAGS) $< -o $@

$(BUILD)/uki_aa64.o: src/uefi/uki.c $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	$(CC_AA64) $(CFLAGS) $< -o $@

$(BUILD)/uki_%.efi: $(BUILD)/uki_%.o
	$(LD_LLD) -flavor link -subsystem:efi_application -entry:uki_main \
	  -out:$@ $<

# The entry of the old kernel starts it with a wrong command line, so only
# the new one can print KAM-LINUX-OK. Its options come from grubenv.
# $(call bls_tree,DIR,KERNEL)
bls_tree = rm -rf $(1) && mkdir -p $(1)/boot/loader/entries $(1)/boot/grub2 && \
	cp $(2) $(1)/boot/vmlinuz-6.9.1 && \
	cp $(BUILD)/test_initrd.img $(1)/boot/initrd.img && \
	printf 'KAM-SECOND' > $(1)/boot/second.img && \
	printf '%s\n' '\# GRUB Environment Block' 'kernelopts=kam-test' \
	  > $(1)/boot/grub2/grubenv && \
	printf '%s\n' 'title KAM test system' 'version 6.9.1' 'sort-key kam' \
	  'linux /boot/vmlinuz-6.9.1' 'initrd /boot/initrd.img' \
	  'options old kernel' > $(1)/boot/loader/entries/kam-6.9.1.conf && \
	printf '%s\n' 'title Wrong machine' 'version 7' 'sort-key a' \
	  'architecture ia32' 'linux /boot/vmlinuz-6.9.1' \
	  > $(1)/boot/loader/entries/ia32.conf

# What a kernel update does. 6.12 is newer than 6.9.
# $(call bls_update,DIR)
bls_update = cp $(1)/boot/vmlinuz-6.9.1 $(1)/boot/vmlinuz-6.12.1 && \
	printf '%s\n' 'title KAM test system' 'version 6.12.1' 'sort-key kam' \
	  'linux /boot/vmlinuz-6.12.1' 'initrd /boot/initrd.img' \
	  'initrd /boot/second.img' 'options $$kernelopts' \
	  'options console=ttyS0' > $(1)/boot/loader/entries/kam-6.12.1.conf

bls_mkfs = $(MKE2FS) -q -F -t ext4 -U $(EXT_UUID) -d $(1) $(2) 16M

# $(call bls_volumes,NAME,KERNEL): NAME_old.img and NAME_new.img
bls_volumes = $(call bls_tree,$(BUILD)/$(1).tree,$(2)) && \
	$(call bls_mkfs,$(BUILD)/$(1).tree,$(BUILD)/$(1)_old.img) && \
	$(call bls_update,$(BUILD)/$(1).tree) && \
	$(call bls_mkfs,$(BUILD)/$(1).tree,$(BUILD)/$(1)_new.img) && \
	rm -rf $(BUILD)/$(1).tree

# A stick with an entry that would come first by its key and version.
$(BUILD)/bls_stick_%.img: $(BUILD)/vmlinuz-%.bin
	printf '%s\n' 'title Entry on a stick' 'version 99' 'sort-key a' \
	  'linux /vmlinuz' 'options stick' > $(BUILD)/bls_stick_$*.conf
	python3 tools/mkesp.py --out $@ --force --sectors 32768 \
	  --extra $<:VMLINUZ \
	  --extra $(BUILD)/bls_stick_$*.conf:loader/entries/stick-99.conf

# $(call bls_esp,ARCH,old or new)
bls_esp = python3 tools/mkesp.py --out $(BUILD)/esp_bls_$(1)_$(2).img --force \
	  --$(1) $(BUILD)/BOOT$(SB_ARCH_$(1)).EFI --startup-nsh --sectors 32768 \
	  --extra $(BUILD)/uki_$(1).efi:EFI/Linux/kamuki-6.13.efi && \
	python3 tools/addpart.py $(BUILD)/esp_bls_$(1)_$(2).img \
	  $(BUILD)/bls_$(1)_$(2).img

BLS_QEMU_x64 = qemu-system-x86_64 \
	  -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW)
BLS_QEMU_aa64 = qemu-system-aarch64 -M virt -cpu cortex-a72 \
	  -bios $(QEMU_AA64_FW) -device ramfb
# $(call bls_boot,ARCH,old or new,NAME,KEYS,EXPECT)
bls_boot = python3 tools/expect_boot.py $(BUILD)/test_bls_$(1)_$(3).log 120 \
	  'Booting 1 in' '$(4)' '$(5)' -- $(BLS_QEMU_$(1)) \
	  -drive format=raw,file=$(BUILD)/esp_bls_$(1)_$(2).img \
	  -drive format=raw,file=$(BUILD)/bls_stick_$(1).img -nographic -net none

test-bls-x64 test-bls-aa64: test-bls-%: uefi-% $(BUILD)/vmlinuz-%.bin \
  $(BUILD)/test_initrd.img $(BUILD)/uki_%.efi $(BUILD)/bls_stick_%.img \
  $(BUILD)/kernel-%.elf
	python3 tools/mkesp.py --out $(BUILD)/esp_bls_$*_plain.img --force \
	  --$* $(BUILD)/BOOT$(SB_ARCH_$*).EFI --startup-nsh --sectors 32768 \
	  --extra $(BUILD)/kernel-$*.elf:KAM/KERNEL.ELF
	$(call bls_boot,$*,plain,plain,,KAM-KERNEL-OK)
	grep -a -q "Entry on a stick" $(BUILD)/test_bls_$*_plain.log
	$(call bls_volumes,bls_$*,$(BUILD)/vmlinuz-$*.bin)
	$(call bls_esp,$*,old)
	$(call bls_esp,$*,new)
	$(call bls_boot,$*,old,old,,KAM-LINUX bad command line)
	$(call bls_boot,$*,new,new,,KAM-LINUX-OK)
	grep -a -q "KAM-LINUX two initrd files" $(BUILD)/test_bls_$*_new.log
	grep -a -q "KAM test system (6.9.1)" $(BUILD)/test_bls_$*_new.log
	grep -a -q "Entry on a stick" $(BUILD)/test_bls_$*_new.log
	! grep -a -q "Wrong machine" $(BUILD)/test_bls_$*_new.log
	! grep -a -i -q "kamuki" $(BUILD)/test_bls_$*_new.log
	$(call bls_boot,$*,new,uki,3,KAM-UKI-OK)
	grep -a -q "KAM test UKI" $(BUILD)/test_bls_$*_uki.log

# --- BIOS: the same system, KAM on a FAT volume without any entry.
test-bios-bls: $(BIOS_PARTS) $(BUILD)/bzimage.bin $(BUILD)/test_initrd.img
	$(call bls_volumes,bls_bios,$(BUILD)/bzimage.bin)
	$(call bios_disk,bios_blsold,--extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF)
	cp $(BUILD)/bios_blsold.img $(BUILD)/bios_blsnew.img
	python3 tools/addpart.py $(BUILD)/bios_blsold.img $(BUILD)/bls_bios_old.img
	python3 tools/addpart.py $(BUILD)/bios_blsnew.img $(BUILD)/bls_bios_new.img
	$(call bios_run,bios_blsold,'KAM-LINUX bad command line')
	$(call bios_run,bios_blsnew,'KAM-LINUX-OK')
	grep -a -q "KAM-LINUX two initrd files" $(BUILD)/test_bios_blsnew.log
	grep -a -q "KAM test system (6.9.1)" $(BUILD)/test_bios_blsnew.log
	! grep -a -q "Wrong machine" $(BUILD)/test_bios_blsnew.log

.PHONY: test-bls-x64 test-bls-aa64 test-bios-bls
