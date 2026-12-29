# The setup disc of Windows as an ISO file, included by the Makefile.

# --- The program that runs in the setup of Windows. It is a part of the
# loader, as the array kam_attach_exe.
WIN_TARGET_x64 := x86_64-unknown-windows-msvc
WIN_TARGET_aa64 := aarch64-unknown-windows-msvc
WIN_MACHINE_x64 := i386:x86-64
WIN_MACHINE_aa64 := arm64

define win_rules
$(BUILD)/win_$(1)/%.lib: src/windows/%.def
	@mkdir -p $$(@D)
	$(LLVM)/llvm-dlltool -m $(WIN_MACHINE_$(1)) -d $$< -l $$@

$(BUILD)/win_$(1)/attach.exe: src/windows/attach.c $(KAM_HEADERS) \
  $(BUILD)/win_$(1)/kernel32.lib $(BUILD)/win_$(1)/virtdisk.lib \
	  $(BUILD)/win_$(1)/ntdll.lib
	$(LLVM)/clang --target=$(WIN_TARGET_$(1)) -ffreestanding -fshort-wchar \
	  -fno-stack-protector -Wall -Wextra -O2 -Iinclude -c $$< \
	  -o $(BUILD)/win_$(1)/attach.obj
	$(LD_LLD) -flavor link -subsystem:console -entry:kam_attach_main \
	  -nodefaultlib -Brepro -out:$$@ $(BUILD)/win_$(1)/attach.obj \
	  $(BUILD)/win_$(1)/kernel32.lib $(BUILD)/win_$(1)/virtdisk.lib \
	  $(BUILD)/win_$(1)/ntdll.lib

$(BUILD)/win_$(1)/attach.h: $(BUILD)/win_$(1)/attach.exe tools/bin2h.py
	python3 tools/bin2h.py $$< $$@ kam_attach_exe

$(BUILD)/windows_$(1).o: CFLAGS += -I$(BUILD)/win_$(1)
$(BUILD)/windows_$(1).o: $(BUILD)/win_$(1)/attach.h
endef
$(eval $(call win_rules,x64))
$(eval $(call win_rules,aa64))

# --- Host test: the changed boot.wim, read by wimlib
$(BUILD)/wincheck: tests/wincheck.c $(CORE_SRCS) $(THIRD_HOST) $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	cc $(CORE_LINK) -O1 tests/wincheck.c -o $@ \
	  -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover

test-winiso: $(BUILD)/wincheck $(BUILD)/win_x64/attach.exe
	python3 tests/test_winiso.py $(BUILD)/wincheck $(BUILD)/win_x64/attach.exe

# --- Boot test: a loader on the disc reads the file that KAM shows. The disc
# also has the loader with the question, which must not start.
$(BUILD)/winboot_%.o: src/uefi/winboot.c $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	$(if $(filter x64,$*),$(CC_X64),$(CC_AA64)) $(CFLAGS) $< -o $@
$(BUILD)/winprompt_%.o: src/uefi/winboot.c $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	$(if $(filter x64,$*),$(CC_X64),$(CC_AA64)) $(CFLAGS) -DKAM_WIN_PROMPT \
	  $< -o $@

WIN_CORE := udf fs blk ext xfs btrfs ntfs exfat fat unpack mem lzx
WINBOOT_x64 = $(WIN_CORE:%=$(BUILD)/%_x64.o) $(THIRD_X64)
WINBOOT_aa64 = $(WIN_CORE:%=$(BUILD)/%_aa64.o) $(THIRD_AA64)

# $(call win_image,NAME,ARCH): the FAT image of a loader
win_image = $(LD_LLD) -flavor link -subsystem:efi_application \
	  -entry:winboot_main -out:$(BUILD)/$(1)_$(2).efi \
	  $(BUILD)/$(1)_$(2).o $(WINBOOT_$(2)) && \
	python3 tools/mkesp.py --out $(BUILD)/$(1)_$(2).img --force \
	  --superfloppy --sectors 8192 --$(2) $(BUILD)/$(1)_$(2).efi

$(BUILD)/testcfg-winiso.ini: winiso.mk
	@mkdir -p $(BUILD)
	printf '%s\n' 'timeout 1' '[iso]' 'label Windows' \
	  'volume 5C26993AAC30424A' 'path /iso/windows.iso' > $@

$(BUILD)/testcfg-winext.ini: winiso.mk
	@mkdir -p $(BUILD)
	printf '%s\n' 'timeout 1' '[iso]' 'label Windows' \
	  'volume $(EXT_UUID)' 'path /iso/windows.iso' > $@

# The volume of KAM itself, which is FAT.
$(BUILD)/testcfg-winfat.ini: winiso.mk
	@mkdir -p $(BUILD)
	printf '%s\n' 'timeout 1' '[iso]' 'label Windows' \
	  'path /KAM/WINDOWS.ISO' > $@

# $(call win_boot,ARCH,NAME,HOST,EXPECT)
win_boot = python3 tools/mkesp.py --out $(BUILD)/esp_$(2)_$(1).img --force \
	  --$(1) $(BUILD)/BOOT$(SB_ARCH_$(1)).EFI --startup-nsh --sectors 32768 \
	  --extra $(BUILD)/testcfg-$(2).ini:KAM/KAM.INI && \
	python3 tools/addpart.py $(BUILD)/esp_$(2)_$(1).img $(3) && \
	python3 tools/expect_boot.py $(BUILD)/test_$(2)_$(1).log 120 \
	  $(4) -- $(BLS_QEMU_$(1)) \
	  -drive format=raw,file=$(BUILD)/esp_$(2)_$(1).img -nographic -net none

test-winiso-x64 test-winiso-aa64: test-winiso-%: uefi-% \
  $(BUILD)/winboot_%.o $(BUILD)/winprompt_%.o $(BUILD)/testcfg-winiso.ini \
  $(BUILD)/testcfg-winext.ini $(BUILD)/testcfg-winfat.ini
	$(MAKE) $(WINBOOT_$*)
	$(call win_image,winboot,$*)
	$(call win_image,winprompt,$*)
	python3 -B tests/fill_win.py tests/images/iso-windows.img.xz \
	  $(BUILD)/windows_$*.iso efisys_noprompt.bin=$(BUILD)/winboot_$*.img \
	  efisys.bin=$(BUILD)/winprompt_$*.img
	python3 -B tests/fill_win.py tests/images/ntfs-host.img.xz \
	  $(BUILD)/winhost_$*.img windows.iso=$(BUILD)/windows_$*.iso
	$(call win_boot,$*,winiso,$(BUILD)/winhost_$*.img,'KAM-WIN-OK')
	! grep -a -q "MB into RAM" $(BUILD)/test_winiso_$*.log
	! grep -a -q "KAM-WIN-PROMPT" $(BUILD)/test_winiso_$*.log
	rm -rf $(BUILD)/winext_$* && mkdir -p $(BUILD)/winext_$*/iso
	cp $(BUILD)/windows_$*.iso $(BUILD)/winext_$*/iso/windows.iso
	$(MKE2FS) -q -F -t ext4 -U $(EXT_UUID) -d $(BUILD)/winext_$* \
	  $(BUILD)/winext_$*.img 48M
	$(call win_boot,$*,winext,$(BUILD)/winext_$*.img,\
	  'only from an NTFS or exFAT partition')
	! grep -a -q "KAM-WIN-" $(BUILD)/test_winext_$*.log
	python3 tools/mkesp.py --out $(BUILD)/esp_winfat_$*.img --force \
	  --$* $(BUILD)/BOOT$(SB_ARCH_$*).EFI --startup-nsh --sectors 98304 \
	  --extra $(BUILD)/testcfg-winfat.ini:KAM/KAM.INI \
	  --extra $(BUILD)/windows_$*.iso:KAM/WINDOWS.ISO
	python3 tools/expect_boot.py $(BUILD)/test_winfat_$*.log 120 \
	  'only from an NTFS or exFAT partition' -- $(BLS_QEMU_$*) \
	  -drive format=raw,file=$(BUILD)/esp_winfat_$*.img -nographic -net none
	! grep -a -q "KAM-WIN-" $(BUILD)/test_winfat_$*.log

# On BIOS there is only a message.
test-bios-winiso: $(BIOS_PARTS) $(BUILD)/testcfg-winiso.ini
	python3 -B tests/fill_win.py tests/images/iso-windows.img.xz \
	  $(BUILD)/windows_bios.iso
	python3 -B tests/fill_win.py tests/images/ntfs-host.img.xz \
	  $(BUILD)/winhost_bios.img windows.iso=$(BUILD)/windows_bios.iso
	$(call bios_disk,bios_winiso,\
	  --extra $(BUILD)/testcfg-winiso.ini:KAM/KAM.INI)
	python3 tools/addpart.py $(BUILD)/bios_winiso.img $(BUILD)/winhost_bios.img
	python3 tools/expect_boot.py $(BUILD)/test_bios_winiso.log 60 \
	  'a Windows ISO needs UEFI' -- qemu-system-x86_64 -m 512 \
	  -drive format=raw,file=$(BUILD)/bios_winiso.img -nographic -net none

.PHONY: test-bios-winiso test-winiso test-winiso-x64 test-winiso-aa64
