# KAM Makefile
BUILD   := build
LLVM    ?= /opt/homebrew/opt/llvm/bin
CC_X64  := $(LLVM)/clang --target=x86_64-unknown-windows
CC_AA64 := $(LLVM)/clang --target=aarch64-unknown-windows
CFLAGS  := -nostdlib -ffreestanding -fno-stack-protector -fshort-wchar \
           -mno-red-zone -Wall -Wextra -O2 -Iinclude -c
QEMU_X64_FW ?= /opt/homebrew/share/qemu/edk2-x86_64-code.fd
QEMU_AA64_FW ?= /opt/homebrew/share/qemu/edk2-aarch64-code.fd
LLVM_OBJCOPY := $(LLVM)/llvm-objcopy

CC_BIOS  := $(LLVM)/clang --target=x86_64-unknown-linux-gnu
# -Os: the loader below 1MB has 14KB.
BCFLAGS  := -ffreestanding -nostdlib -fno-stack-protector \
            -fno-unwind-tables -fno-asynchronous-unwind-tables \
            -mno-red-zone -Wall -Wextra -Os -Iinclude -c
KAM_HEADERS := $(wildcard include/kam/*.h)
BIOS_HEADERS := $(KAM_HEADERS)
KERN_HEADERS := include/kam/types.h include/kam/memmap.h \
                include/kam/elf.h include/kam/raw_serial.h

CC_X64_LNX  := $(LLVM)/clang --target=x86_64-unknown-linux-gnu
CC_AA64_LNX := $(LLVM)/clang --target=aarch64-unknown-linux-gnu
KCFLAGS  := -ffreestanding -nostdlib -fno-stack-protector \
            -fno-unwind-tables -fno-asynchronous-unwind-tables \
            -mno-red-zone -Wall -Wextra -O2 -Iinclude -c

# The menu shows it, and the packages have it in their names.
VERSION ?= $(shell cat VERSION)
$(BUILD)/menu_x64.o $(BUILD)/menu_aa64.o $(BUILD)/menu_bios.o: VERSION
$(BUILD)/menu_x64.o $(BUILD)/menu_aa64.o: \
  CFLAGS += -DKAM_VERSION='"$(VERSION)"'
$(BUILD)/menu_bios.o: BCFLAGS += -DKAM_VERSION='"$(VERSION)"'

include third_party.mk

.PHONY: all bios bios-img usb-img test-bios-config test-bios-bigfile test-bios-pwd test-bios-pwdbad check-uefi uefi-x64 uefi-aa64 kernel-x64 kernel-aa64 hello-x64 hello-aa64 esp testiso run-x64 run-aa64 run-bios test-x64 test-aa64 test-chain-x64 test-chain-aa64 test-iso-x64 test-iso-aa64 test-isoboot-x64 test-isobig-x64 test-config-x64 test-config-aa64 test-gop-x64 test-gop-aa64 test-win-x64 test-linux-x64 test-linux-aa64 test-linux-real-x64 test-linux-real-aa64 test-cd-bios test-cd-efi test-usb-bios test-usb-efi test-multivol-x64 test-parts-x64 test-bigfile-x64 test-fullmenu-x64 test-menu-x64 test-menu-aa64 test-bios-menu test-longcmd-x64 test-otherloader-x64 test-nogop-x64 test-bios-32bit test-bios-badaddr test-bios-bigmap test-bios-gpt test-bios-core test-bios-highram test-bios-linux test-bios-badlinux test-linux-real-bios test-noacpi-aa64 test-pwd-x64 test-pwddeny-x64 test-pwdbad-x64 test-pwd-aa64 test-pwddeny-aa64 test-bios unittest complexity check-msvc test-all clean

# Full matrix in one go (CI entry point). BIOS first (fastest), then
# host checks, then UEFI x64, then the slower aa64 + media tests.
test-all: test-bios unittest complexity check-msvc check-install \
  test-x64 test-chain-x64 test-iso-x64 test-isoboot-x64 test-isobig-x64 \
  test-config-x64 test-win-x64 \
  test-linux-x64 test-gop-x64 test-cd-bios test-cd-efi test-usb-bios \
  test-usb-efi test-multivol-x64 test-parts-x64 test-bigfile-x64 \
  test-fullmenu-x64 test-otherloader-x64 test-nogop-x64 test-bios-32bit \
  test-bios-badaddr test-bios-bigmap test-bios-config test-bios-bigfile \
  test-bios-pwd test-bios-pwdbad \
  test-menu-x64 test-menu-aa64 test-bios-menu test-longcmd-x64 \
  test-pwd-x64 test-pwddeny-x64 test-pwdbad-x64 \
  test-aa64 test-noacpi-aa64 test-chain-aa64 test-iso-aa64 test-config-aa64 \
  test-linux-aa64 test-gop-aa64 test-pwd-aa64 test-pwddeny-aa64 \
  test-live-x64 test-live-aa64 test-livefat-x64 test-livefat-aa64 test-bios-live \
  test-winiso test-winiso-x64 test-winiso-aa64 test-bios-winiso \
  test-fs test-ext-x64 test-ext-aa64 test-bios-ext test-bios-extpwd \
  test-fsboot-x64 test-fsboot-aa64 test-bios-fsboot \
  test-subvol-x64 test-subvol-aa64 test-bios-subvol \
  test-twodisks-x64 test-twodisks-aa64 test-bios-twodisks \
  test-bios-cfgvol test-bios-home test-bios-gpt test-bios-core test-bios-highram \
  test-bios-linux test-bios-badlinux \
  test-state-x64 test-state-aa64 test-bios-state test-bios-stateext \
  test-bios-statedeny test-statedeny-x64 test-statedeny-aa64 \
  test-bootlog-x64 test-bootlog-aa64 \
  test-theme-x64 test-theme-aa64 test-bios-theme \
  test-bls-x64 test-bls-aa64 test-bios-bls \
  test-luks-x64 test-luks-aa64 test-bios-luks \
  test-keys-x64 test-keys-aa64 test-bios-keys \
  test-edit-x64 test-edit-aa64 test-editpwd-x64 test-editpwd-aa64 \
  test-bios-edit test-installed-x64 \
  test-secboot-x64 test-secboot-aa64
	@echo "test-all: full matrix green"

all: bios-img check-uefi uefi-x64 uefi-aa64 kernel-x64 kernel-aa64 hello-x64 hello-aa64

bios: $(BUILD)/mbr.bin
	@echo "MBR: $< ($$(wc -c < $<) bytes)"

$(BUILD)/mbr.bin: src/bios/mbr.asm
	@mkdir -p $(BUILD)
	nasm -f bin $< -o $@
	@sz=$$(wc -c < $@); test "$$sz" -eq 512 || (echo "MBR must be 512 bytes: $$sz"; exit 1)
	@test "$$(tail -c 2 $@ | od -An -tx1 | tr -d ' \n')" = "55aa" || (echo "MBR signature missing"; exit 1)

# Compiler present, code sane? (no linking needed)
check-uefi:
	@mkdir -p $(BUILD)
	$(LLVM)/clang -fsyntax-only -ffreestanding -fshort-wchar -Wall -Wextra \
	  -Iinclude --target=x86_64-unknown-windows src/uefi/kam.c && echo "UEFI x64 syntax OK"
	$(LLVM)/clang -fsyntax-only -ffreestanding -fshort-wchar -Wall -Wextra \
	  -Iinclude --target=aarch64-unknown-windows src/uefi/kam.c && echo "UEFI aa64 syntax OK"

# MSVC-compat check (clang-cl, compile only, objects discarded).
# src/bios is x86-only by design, hence absent from the aa64 list.
# clang-cl is clang in cl mode; Debian and Ubuntu install no plain clang-cl.
CLANG_CL ?= $(LLVM)/clang --driver-mode=cl
CL_X64 := $(CLANG_CL) /c /Iinclude /I$(BUILD)/win_x64 $(THIRD_INC) -Ithird_party/shim '/DKAM_VERSION="0"' --target=x86_64-windows
CL_AA64 := $(CLANG_CL) /c /Iinclude /I$(BUILD)/win_aa64 $(THIRD_INC) -Ithird_party/shim '/DKAM_VERSION="0"' --target=aarch64-windows
CL_SRCS_X64 := $(wildcard src/uefi/*.c src/core/*.c src/bios/*.c) \
               src/linux/vmlinuz.c
CL_SRCS_AA64 := $(wildcard src/uefi/*.c src/core/*.c) \
                src/kernel/kam_kernel.c src/linux/vmlinuz.c

check-msvc: $(BUILD)/win_x64/attach.h $(BUILD)/win_aa64/attach.h
	@mkdir -p $(BUILD)
	@for f in $(CL_SRCS_X64); do \
	  $(CL_X64) $$f /Fobuild/cltest.obj || exit 1; \
	done
	@for f in $(CL_SRCS_AA64); do \
	  $(CL_AA64) $$f /Fobuild/cltest.obj || exit 1; \
	done
	@rm -f $(BUILD)/cltest.obj
	@echo "MSVC-compat: clang-cl clean on x64 + aa64"

# A real .efi link needs ld.lld: brew install lld
LD_LLD := $(shell command -v ld.lld 2>/dev/null || echo $(LLVM)/ld.lld)

uefi-x64: $(BUILD)/BOOTX64.EFI
uefi-aa64: $(BUILD)/BOOTAA64.EFI

# src/core is shared with the BIOS path, src/uefi is not.
$(BUILD)/%_x64.o: src/uefi/%.c $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	$(CC_X64) $(CFLAGS) $< -o $@

$(BUILD)/%_aa64.o: src/uefi/%.c $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	$(CC_AA64) $(CFLAGS) $< -o $@

$(BUILD)/%_x64.o: src/core/%.c $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	$(CC_X64) $(CFLAGS) $< -o $@

$(BUILD)/%_aa64.o: src/core/%.c $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	$(CC_AA64) $(CFLAGS) $< -o $@

UEFI_MODULES := kam scan screen keys iso gop linux bootlog ramdisk cdrom windows secure \
                config entries menu sha256 fsdriver fs blk part lvm ext xfs btrfs \
                unpack json crypt luks unlock password keymap fat findbls bls version pe edit recovery state remember mem \
                theme bmp paint ntfs exfat iso9660 udf lzx winiso grublex grubcfg isolive
UEFI_X64_OBJS := $(UEFI_MODULES:%=$(BUILD)/%_x64.o) $(THIRD_X64)
UEFI_AA64_OBJS := $(UEFI_MODULES:%=$(BUILD)/%_aa64.o) $(THIRD_AA64)

$(BUILD)/BOOTX64.EFI: $(UEFI_X64_OBJS)
	@test -x $(LD_LLD) || (echo "ld.lld missing: brew install lld"; exit 1)
	$(LD_LLD) -flavor link -subsystem:efi_application -entry:efi_main \
	  -out:$@ $(UEFI_X64_OBJS)

$(BUILD)/BOOTAA64.EFI: $(UEFI_AA64_OBJS)
	@test -x $(LD_LLD) || (echo "ld.lld missing: brew install lld"; exit 1)
	$(LD_LLD) -flavor link -subsystem:efi_application -entry:efi_main \
	  -out:$@ $(UEFI_AA64_OBJS)

# --- HELLO.EFI chainload fixtures (entry: hello_main)
$(BUILD)/hello_x64.o: src/uefi/hello.c $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	$(CC_X64) $(CFLAGS) src/uefi/hello.c -o $@

$(BUILD)/hello_aa64.o: src/uefi/hello.c $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	$(CC_AA64) $(CFLAGS) src/uefi/hello.c -o $@

hello-x64: $(BUILD)/HELLOX64.EFI
hello-aa64: $(BUILD)/HELLOAA64.EFI

$(BUILD)/HELLOX64.EFI: $(BUILD)/hello_x64.o
	@test -x $(LD_LLD) || (echo "ld.lld missing: brew install lld"; exit 1)
	$(LD_LLD) -flavor link -subsystem:efi_application -entry:hello_main \
	  -out:$@ $(BUILD)/hello_x64.o

$(BUILD)/HELLOAA64.EFI: $(BUILD)/hello_aa64.o
	@test -x $(LD_LLD) || (echo "ld.lld missing: brew install lld"; exit 1)
	$(LD_LLD) -flavor link -subsystem:efi_application -entry:hello_main \
	  -out:$@ $(BUILD)/hello_aa64.o

esp: uefi-x64 kernel-x64 hello-x64 testiso
	python3 tools/mkesp.py --out $(BUILD)/esp.img --force --x64 $(BUILD)/BOOTX64.EFI --startup-nsh \
	  --extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/HELLOX64.EFI:KAM/HELLO.EFI \
	  --extra $(BUILD)/test.iso:KAM/TEST.ISO

testiso: $(BUILD)/test.iso

$(BUILD)/test.iso: tools/mkiso.py
	@mkdir -p $(BUILD)
	python3 tools/mkiso.py --out $@

run-bios: bios-img
	qemu-system-x86_64 -drive format=raw,file=$(BUILD)/bios.img -nographic -net none

run-x64: esp
	qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,file=$(BUILD)/esp.img -nographic -net none

run-aa64: uefi-aa64
	python3 tools/mkesp.py --out $(BUILD)/esp_aa64.img --force --aa64 $(BUILD)/BOOTAA64.EFI --startup-nsh
	qemu-system-aarch64 -M virt -cpu cortex-a72 -bios $(QEMU_AA64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_aa64.img -nographic -net none -device ramfb

test-x64: esp
	python3 tools/drive_boot.py $(BUILD)/test_x64.log 40 'KAM-KERNEL-OK' '' 20 -- \
	  qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,file=$(BUILD)/esp.img -nographic -net none
	python3 tools/fatread.py $(BUILD)/esp.img KAM/BOOT.LOG | grep -q "exiting boot services"
	python3 tests/log_check.py $(BUILD)/esp.img

# Several tests boot from esp.img. QEMU is killed at the end of a test, which
# can cut a write of the firmware and damage the FAT for the next test. So a
# test that does not read the image afterwards boots with snapshot=on.
test-chain-x64: esp
	python3 tools/drive_boot.py $(BUILD)/test_chain_x64.log 40 'KAM-HELLO' '2' 20 -- \
	  qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,snapshot=on,file=$(BUILD)/esp.img -nographic -net none

test-aa64: uefi-aa64 kernel-aa64 hello-aa64 testiso
	python3 tools/mkesp.py --out $(BUILD)/esp_aa64.img --force --aa64 $(BUILD)/BOOTAA64.EFI --startup-nsh \
	  --extra $(BUILD)/kernel-aa64.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/HELLOAA64.EFI:KAM/HELLO.EFI \
	  --extra $(BUILD)/test.iso:KAM/TEST.ISO
	python3 tools/drive_boot.py $(BUILD)/test_aa64.log 90 'KAM-KERNEL-OK' '' 55 -- \
	  qemu-system-aarch64 -M virt -cpu cortex-a72 -bios $(QEMU_AA64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_aa64.img -nographic -net none -device ramfb
	python3 tools/fatread.py $(BUILD)/esp_aa64.img KAM/BOOT.LOG | grep -q "exiting boot services"
	grep -a -q "jumping to kernel" $(BUILD)/test_aa64.log

# --- No ACPI tables: the serial address is unknown, so the loader must not
# touch one. The test kernel has its own address and still reports.
test-noacpi-aa64: uefi-aa64 kernel-aa64
	python3 tools/mkesp.py --out $(BUILD)/esp_noacpi_aa64.img --force --aa64 $(BUILD)/BOOTAA64.EFI --startup-nsh \
	  --extra $(BUILD)/kernel-aa64.elf:KAM/KERNEL.ELF
	python3 tools/drive_boot.py $(BUILD)/test_noacpi_aa64.log 90 'KAM-KERNEL-OK' '' 55 -- \
	  qemu-system-aarch64 -M virt,acpi=off -cpu cortex-a72 -bios $(QEMU_AA64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_noacpi_aa64.img -nographic -net none -device ramfb
	! grep -a -q "jumping to kernel" $(BUILD)/test_noacpi_aa64.log

test-iso-x64: esp
	python3 tools/drive_boot.py $(BUILD)/test_iso_x64.log 40 'iso boot returned' '3' 20 -- \
	  qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,snapshot=on,file=$(BUILD)/esp.img -nographic -net none
	grep -a -q "KAM-ISO-OK" $(BUILD)/test_iso_x64.log
	grep -a -q "no UEFI loader for this machine in the ISO" $(BUILD)/test_iso_x64.log

# --- ISO boot: only the ISO holds HELLO.EFI (as its default loader), so its
# output proves that the loader on the RAM disk ran.
$(BUILD)/esp_hello.img: $(BUILD)/HELLOX64.EFI
	python3 tools/mkesp.py --out $@ --force --sectors 16384 --superfloppy --x64 $<

$(BUILD)/hello.iso: $(BUILD)/stage2.bin $(BUILD)/mbr_cd.bin $(BUILD)/esp_hello.img
	python3 tools/mkiso.py --bootable --out $@ --stage2 $(BUILD)/stage2.bin \
	  --mbr $(BUILD)/mbr_cd.bin --efiimg $(BUILD)/esp_hello.img

$(BUILD)/esp_isoboot.img: uefi-x64 $(BUILD)/hello.iso
	python3 tools/mkesp.py --out $@ --force --x64 $(BUILD)/BOOTX64.EFI --startup-nsh \
	  --extra $(BUILD)/hello.iso:KAM/HELLO.ISO

test-isoboot-x64: $(BUILD)/esp_isoboot.img
	python3 tools/drive_boot.py $(BUILD)/test_isoboot_x64.log 40 'iso boot returned' '' 20 -- \
	  qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_isoboot.img -nographic -net none
	grep -a -q "KAM-HELLO" $(BUILD)/test_isoboot_x64.log

# An ISO larger than the free RAM (110MB, the machine has 128MB) gets a
# message, not a crash.
$(BUILD)/esp_bigiso.img: uefi-x64 $(BUILD)/hello.iso
	cp $(BUILD)/hello.iso $(BUILD)/big.iso
	dd if=/dev/zero of=$(BUILD)/big.iso bs=1048576 seek=109 count=1 conv=notrunc 2>/dev/null
	python3 tools/mkesp.py --out $@ --force --sectors 262144 --x64 $(BUILD)/BOOTX64.EFI --startup-nsh \
	  --extra $(BUILD)/big.iso:KAM/BIG.ISO

test-isobig-x64: $(BUILD)/esp_bigiso.img
	python3 tools/drive_boot.py $(BUILD)/test_isobig_x64.log 40 'iso boot returned' '' 20 -- \
	  qemu-system-x86_64 -m 128 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_bigiso.img -nographic -net none
	grep -a -q "not enough free RAM for this ISO" $(BUILD)/test_isobig_x64.log

test-iso-aa64: uefi-aa64 kernel-aa64 hello-aa64 testiso
	python3 tools/mkesp.py --out $(BUILD)/esp_aa64.img --force --aa64 $(BUILD)/BOOTAA64.EFI --startup-nsh \
	  --extra $(BUILD)/kernel-aa64.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/HELLOAA64.EFI:KAM/HELLO.EFI \
	  --extra $(BUILD)/test.iso:KAM/TEST.ISO
	python3 tools/drive_boot.py $(BUILD)/test_iso_aa64.log 90 'iso boot returned' '3' 55 -- \
	  qemu-system-aarch64 -M virt -cpu cortex-a72 -bios $(QEMU_AA64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_aa64.img -nographic -net none -device ramfb
	grep -a -q "KAM-ISO-OK" $(BUILD)/test_iso_aa64.log
	grep -a -q -e "no RAM disk support" -e "no UEFI loader for this machine" $(BUILD)/test_iso_aa64.log

# --- Static config test images (timeout 1, default 2 -> HELLO, no keys)
$(BUILD)/testcfg.ini:
	@mkdir -p $(BUILD)
	printf '%s\n' '# KAM test config' 'timeout 1' 'default 2' '' \
	  '[kernel]' 'label Test Kernel Entry' 'path \KAM\KERNEL.ELF' '' \
	  '[chain]' 'label Hello Chain Entry' 'path \KAM\HELLO.EFI' > $@

$(BUILD)/esp_cfg.img: uefi-x64 kernel-x64 hello-x64 testiso $(BUILD)/testcfg.ini
	python3 tools/mkesp.py --out $@ --force --x64 $(BUILD)/BOOTX64.EFI --startup-nsh \
	  --extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/HELLOX64.EFI:KAM/HELLO.EFI \
	  --extra $(BUILD)/test.iso:KAM/TEST.ISO \
	  --extra $(BUILD)/testcfg.ini:KAM/KAM.INI

$(BUILD)/esp_cfg_aa64.img: uefi-aa64 kernel-aa64 hello-aa64 testiso $(BUILD)/testcfg.ini
	python3 tools/mkesp.py --out $@ --force --aa64 $(BUILD)/BOOTAA64.EFI --startup-nsh \
	  --extra $(BUILD)/kernel-aa64.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/HELLOAA64.EFI:KAM/HELLO.EFI \
	  --extra $(BUILD)/test.iso:KAM/TEST.ISO \
	  --extra $(BUILD)/testcfg.ini:KAM/KAM.INI

test-config-x64: $(BUILD)/esp_cfg.img
	python3 tools/drive_boot.py $(BUILD)/test_config_x64.log 40 'KAM-HELLO' '' 20 -- \
	  qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_cfg.img -nographic -net none

test-config-aa64: $(BUILD)/esp_cfg_aa64.img
	python3 tools/drive_boot.py $(BUILD)/test_config_aa64.log 90 'KAM-HELLO' '' 55 -- \
	  qemu-system-aarch64 -M virt -cpu cortex-a72 -bios $(QEMU_AA64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_cfg_aa64.img -nographic -net none -device ramfb

# --- Windows stub layout (bootmgfw = HELLO copy, BCD/WIM marker stubs)
$(BUILD)/WINMGFW.EFI: $(BUILD)/HELLOX64.EFI
	cp $(BUILD)/HELLOX64.EFI $@

$(BUILD)/win_bcd.stub:
	printf 'KAM-WIN-STUB-BCD' > $@

$(BUILD)/win_wim.stub:
	printf 'KAM-WIN-STUB-WIM' > $@

$(BUILD)/esp_win.img: uefi-x64 kernel-x64 hello-x64 testiso $(BUILD)/WINMGFW.EFI $(BUILD)/win_bcd.stub $(BUILD)/win_wim.stub
	python3 tools/mkesp.py --out $@ --force --x64 $(BUILD)/BOOTX64.EFI --startup-nsh \
	  --extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/HELLOX64.EFI:KAM/HELLO.EFI \
	  --extra $(BUILD)/test.iso:KAM/TEST.ISO \
	  --extra $(BUILD)/WINMGFW.EFI:EFI/Microsoft/Boot/bootmgfw.efi \
	  --extra $(BUILD)/win_bcd.stub:EFI/Microsoft/Boot/BCD \
	  --extra $(BUILD)/win_wim.stub:sources/install.wim

test-win-x64: $(BUILD)/esp_win.img
	python3 tools/drive_boot.py $(BUILD)/test_win_x64.log 40 'KAM-HELLO' '2' 20 -- \
	  qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_win.img -nographic -net none

# --- Second test volume (HELLO2 at root, nothing else)
$(BUILD)/hello2_x64.o: src/uefi/hello2.c $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	$(CC_X64) $(CFLAGS) src/uefi/hello2.c -o $@

$(BUILD)/HELLO2X64.EFI: $(BUILD)/hello2_x64.o
	@test -x $(LD_LLD) || (echo "ld.lld missing: brew install lld"; exit 1)
	$(LD_LLD) -flavor link -subsystem:efi_application -entry:hello2_main \
	  -out:$@ $(BUILD)/hello2_x64.o

$(BUILD)/hello3_x64.o: src/uefi/hello3.c $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	$(CC_X64) $(CFLAGS) src/uefi/hello3.c -o $@

$(BUILD)/HELLO3X64.EFI: $(BUILD)/hello3_x64.o
	@test -x $(LD_LLD) || (echo "ld.lld missing: brew install lld"; exit 1)
	$(LD_LLD) -flavor link -subsystem:efi_application -entry:hello3_main \
	  -out:$@ $(BUILD)/hello3_x64.o

$(BUILD)/esp2.img: $(BUILD)/HELLO2X64.EFI
	python3 tools/mkesp.py --out $@ --force --sectors 16384 \
	  --extra $(BUILD)/HELLO2X64.EFI:HELLO2.EFI

test-multivol-x64: esp $(BUILD)/esp2.img
	python3 tools/drive_boot.py $(BUILD)/test_multivol_x64.log 70 'KAM-HELLO2' '4' 40 -- \
	  qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,file=$(BUILD)/esp.img \
	  -drive format=raw,file=$(BUILD)/esp2.img -nographic -net none
	python3 tools/fatread.py $(BUILD)/esp.img KAM/BOOT.LOG | grep -q "chainload returned"

# --- No display adapter: the boot goes on without the header art
test-nogop-x64: esp
	python3 tools/drive_boot.py $(BUILD)/test_nogop_x64.log 40 'KAM-KERNEL-OK' '' 20 -- \
	  qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,snapshot=on,file=$(BUILD)/esp.img -nographic -net none -vga none
	! grep -a -q "GOP " $(BUILD)/test_nogop_x64.log

# --- Scan stress: a menu longer than the screen whose last entry only a
# cursor key reaches (up goes around to the end), a name longer than 200
# characters next to it, and a default loader on a second disk.
LONGNAME := $(shell printf 'x%.0s' $$(seq 1 210))

$(BUILD)/esp_full.img: uefi-x64 kernel-x64 hello-x64 $(BUILD)/HELLO3X64.EFI
	python3 tools/mkesp.py --out $@ --force --x64 $(BUILD)/BOOTX64.EFI --startup-nsh \
	  --extra $(BUILD)/kernel-x64.elf:KAM/$(LONGNAME).txt \
	  --extra $(BUILD)/kernel-x64.elf:KAM/OLDKERNEL.ELF \
	  --extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF \
	  $$(for i in $$(seq 10 59); do \
	    printf -- '--extra $(BUILD)/HELLOX64.EFI:H%s.EFI ' $$i; done) \
	  --extra $(BUILD)/HELLO3X64.EFI:LAST.EFI

test-fullmenu-x64: $(BUILD)/esp_full.img
	python3 tools/expect_boot.py $(BUILD)/test_fullmenu_x64.log 60 \
	  'Booting 1 in' '\u' 'LAST.EFI' '\r' 'KAM-HELLO3' -- \
	  qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_full.img -nographic -net none

# --- Arrow keys, Enter and a submenu. The first entry is a program for
# UEFI, so only the way through the submenu starts the kernel.
$(BUILD)/testcfg-menu.ini:
	@mkdir -p $(BUILD)
	printf '%s\n' 'timeout 5' '[chain]' 'label First' 'path \KAM\HELLO.EFI' \
	  '[menu]' 'label Older kernels' \
	  '[kernel]' 'label Kernel in the submenu' 'path \KAM\KERNEL.ELF' \
	  '[main]' '[chain]' 'label Below' 'path \KAM\HELLO.EFI' > $@

MENU_STEPS := 'Booting 1 in' '\d\r' 'Kernel in the submenu' '\r' 'KAM-KERNEL-OK'

$(BUILD)/esp_menu_x64.img: uefi-x64 kernel-x64 hello-x64 $(BUILD)/testcfg-menu.ini
	python3 tools/mkesp.py --out $@ --force --x64 $(BUILD)/BOOTX64.EFI --startup-nsh \
	  --extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/HELLOX64.EFI:KAM/HELLO.EFI \
	  --extra $(BUILD)/testcfg-menu.ini:KAM/KAM.INI

$(BUILD)/esp_menu_aa64.img: uefi-aa64 kernel-aa64 hello-aa64 $(BUILD)/testcfg-menu.ini
	python3 tools/mkesp.py --out $@ --force --aa64 $(BUILD)/BOOTAA64.EFI --startup-nsh \
	  --extra $(BUILD)/kernel-aa64.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/HELLOAA64.EFI:KAM/HELLO.EFI \
	  --extra $(BUILD)/testcfg-menu.ini:KAM/KAM.INI

# The first row of the menu names the version in the file VERSION.
shows_version = grep -a -q -E \
	  "KAM $$(sed 's/[.]/[.]/g' VERSION)([^0-9.]|$$)" $(1) || \
	  (echo "FAIL: the menu does not show the version"; exit 1)

test-menu-x64: $(BUILD)/esp_menu_x64.img
	python3 tools/expect_boot.py $(BUILD)/test_menu_x64.log 60 $(MENU_STEPS) -- \
	  qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_menu_x64.img -nographic -net none
	$(call shows_version,$(BUILD)/test_menu_x64.log)

test-menu-aa64: $(BUILD)/esp_menu_aa64.img
	python3 tools/expect_boot.py $(BUILD)/test_menu_aa64.log 90 $(MENU_STEPS) -- \
	  qemu-system-aarch64 -M virt -cpu cortex-a72 -bios $(QEMU_AA64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_menu_aa64.img -nographic -net none -device ramfb
	$(call shows_version,$(BUILD)/test_menu_aa64.log)

$(BUILD)/esp_other.img: $(BUILD)/HELLO2X64.EFI
	python3 tools/mkesp.py --out $@ --force --sectors 16384 --x64 $(BUILD)/HELLO2X64.EFI

test-otherloader-x64: esp $(BUILD)/esp_other.img
	python3 tools/drive_boot.py $(BUILD)/test_otherloader_x64.log 40 'KAM-HELLO2' '4' 20 -- \
	  qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,snapshot=on,file=$(BUILD)/esp.img \
	  -drive format=raw,file=$(BUILD)/esp_other.img -nographic -net none

# --- Kernel file with a long name and more than 128KB. The code comes after
# 192KB, so a loader that gets a later part of the file wrong cannot pass.
$(BUILD)/kernel-big.elf: $(BUILD)/kernel-x64.elf
	$(LD_LLD) -T linker/kernel_x64.ld --defsym=KAM_PAD=0x30000 -o $@ \
	  $(BUILD)/kam_kernel_x64.o

$(BUILD)/testcfg-big.ini:
	@mkdir -p $(BUILD)
	printf '%s\n' 'timeout 1' '[kernel]' 'label Big Kernel' \
	  'path \KAM\a-kernel-with-a-really-long-file-name-6.18.2.elf' > $@

$(BUILD)/esp_big.img: uefi-x64 $(BUILD)/kernel-big.elf $(BUILD)/testcfg-big.ini
	python3 tools/mkesp.py --out $@ --force --x64 $(BUILD)/BOOTX64.EFI --startup-nsh \
	  --extra $(BUILD)/kernel-big.elf:KAM/a-kernel-with-a-really-long-file-name-6.18.2.elf \
	  --extra $(BUILD)/testcfg-big.ini:KAM/KAM.INI

test-bigfile-x64: $(BUILD)/esp_big.img
	python3 tools/drive_boot.py $(BUILD)/test_bigfile_x64.log 40 'KAM-KERNEL-OK' '' 20 -- \
	  qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_big.img -nographic -net none

# --- Two-partition image (ESP + data) proving same-disk second volumes
$(BUILD)/esp_parts.img: uefi-x64 kernel-x64 hello-x64 testiso $(BUILD)/HELLO3X64.EFI
	python3 tools/mkesp.py --out $@ --force --x64 $(BUILD)/BOOTX64.EFI --startup-nsh \
	  --extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/HELLOX64.EFI:KAM/HELLO.EFI \
	  --extra $(BUILD)/test.iso:KAM/TEST.ISO \
	  --data-mb 8 --data-extra $(BUILD)/HELLO3X64.EFI:HELLO3.EFI

test-parts-x64: $(BUILD)/esp_parts.img
	python3 tools/drive_boot.py $(BUILD)/test_parts_x64.log 70 'KAM-HELLO3' '4' 40 -- \
	  qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_parts.img -nographic -net none

# --- No function above cyclomatic complexity 10 (pip/brew: lizard)
LIZARD ?= lizard
complexity:
	$(LIZARD) -C 10 -w src include tests tools
	@echo "complexity: every function is at 10 or below"

# --- Host unit tests (pure logic + image structure, no firmware)
# What every host test is linked with.
CORE_SRCS := $(wildcard src/core/*.c)
CORE_LINK := -DKAM_VERSION='"$(VERSION)"' -I include $(THIRD_INC) $(CORE_SRCS) $(THIRD_HOST)
UNIT_SRCS := tests/unittest.c src/uefi/iso.c
$(BUILD)/unittest: $(UNIT_SRCS) $(CORE_SRCS) $(THIRD_HOST) include/kam/*.h
	cc $(CORE_LINK) $(UNIT_SRCS) -o $@ \
	  -g -fsanitize=address -fno-sanitize-recover=all -Wall -Wextra

$(BUILD)/unit_bls: tests/unit_bls.c $(CORE_SRCS) $(THIRD_HOST) $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	cc $(CORE_LINK) tests/unit_bls.c -o $@ \
	  -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra

$(BUILD)/unit_state: tests/unit_state.c $(CORE_SRCS) $(THIRD_HOST) $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	cc $(CORE_LINK) tests/unit_state.c -o $@ \
	  -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra

$(BUILD)/unit_theme: tests/unit_theme.c $(CORE_SRCS) $(THIRD_HOST) $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	cc $(CORE_LINK) tests/unit_theme.c -o $@ \
	  -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra

$(BUILD)/unit_unlock: tests/unit_unlock.c $(CORE_SRCS) $(THIRD_HOST) $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	cc $(CORE_LINK) tests/unit_unlock.c -o $@ \
	  -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra

$(BUILD)/unit_keymap: tests/unit_keymap.c $(CORE_SRCS) $(THIRD_HOST) $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	cc $(CORE_LINK) tests/unit_keymap.c -o $@ \
	  -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra

$(BUILD)/unit_grubcfg: tests/unit_grubcfg.c $(CORE_SRCS) $(THIRD_HOST) $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	cc $(CORE_LINK) tests/unit_grubcfg.c -o $@ \
	  -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra

unittest: testiso esp $(BUILD)/unittest $(BUILD)/unit_bls $(BUILD)/unit_state \
  $(BUILD)/unit_theme $(BUILD)/unit_unlock $(BUILD)/unit_keymap $(BUILD)/unit_grubcfg
	./$(BUILD)/unittest
	./$(BUILD)/unit_bls
	./$(BUILD)/unit_state
	./$(BUILD)/unit_theme
	./$(BUILD)/unit_unlock
	./$(BUILD)/unit_keymap
	./$(BUILD)/unit_grubcfg
	python3 tests/test_tools.py
	python3 tools/mkesp.py --out $(BUILD)/ut.img --force --sectors 8192 --x64 /dev/null \
	  --extra $(BUILD)/test.iso:KAM/TEST.ISO \
	  --extra $(BUILD)/test.iso:KAM/VERYLONGNAME.TXT
	python3 tools/imgcheck.py $(BUILD)/ut.img --expect KAM/TEST.ISO
	python3 tools/imgcheck.py $(BUILD)/esp.img --expect KAM/KERNEL.ELF
	python3 tools/isoinfo.py $(BUILD)/test.iso --sha256 | grep -q HELLO.TXT
	python3 tools/mkesp.py --out /dev/null --force --x64 /dev/null 2>&1 | grep -q refusing
	python3 tools/mkesp.py --out $(BUILD)/ut.img --sectors 8192 --x64 /dev/null 2>&1 | grep -q "use --force"
	@echo "unittest: images OK"

# --- Password test images (hash of "kamboot", fixed test salt)
$(BUILD)/testpwd.ini:
	@mkdir -p $(BUILD)
	python3 tools/mkpasswd.py --password kamboot --salt KAMTESTSALT --timeout 5 > $@
	printf '%s\n' '' '[kernel]' 'label Pwd Kernel' 'path \KAM\KERNEL.ELF' >> $@

$(BUILD)/esp_pwd.img: uefi-x64 kernel-x64 $(BUILD)/testpwd.ini
	python3 tools/mkesp.py --out $@ --force --x64 $(BUILD)/BOOTX64.EFI --startup-nsh \
	  --extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/testpwd.ini:KAM/KAM.INI

$(BUILD)/esp_pwd_aa64.img: uefi-aa64 kernel-aa64 $(BUILD)/testpwd.ini
	python3 tools/mkesp.py --out $@ --force --aa64 $(BUILD)/BOOTAA64.EFI --startup-nsh \
	  --extra $(BUILD)/kernel-aa64.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/testpwd.ini:KAM/KAM.INI

test-pwd-x64: $(BUILD)/esp_pwd.img
	python3 tools/drive_boot.py $(BUILD)/test_pwd_x64.log 40 'KAM-KERNEL-OK' 'kamboot\r' 20 -- \
	  qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_pwd.img -nographic -net none

test-pwddeny-x64: $(BUILD)/esp_pwd.img
	python3 tools/drive_boot.py $(BUILD)/test_pwddeny_x64.log 60 'access denied' 'wrong\r' 40 -- \
	  qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_pwd.img -nographic -net none
	! grep -a -q "KAM-KERNEL" $(BUILD)/test_pwddeny_x64.log

# A password hash that lost a digit must stop the boot, not unlock it.
$(BUILD)/testpwdbad.ini: $(BUILD)/testpwd.ini
	sed 's/^\(password_hash .*\).$$/\1/' $< > $@

$(BUILD)/esp_pwdbad.img: uefi-x64 kernel-x64 $(BUILD)/testpwdbad.ini
	python3 tools/mkesp.py --out $@ --force --x64 $(BUILD)/BOOTX64.EFI --startup-nsh \
	  --extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/testpwdbad.ini:KAM/KAM.INI

test-pwdbad-x64: $(BUILD)/esp_pwdbad.img
	python3 tools/drive_boot.py $(BUILD)/test_pwdbad_x64.log 40 'password setting is broken' '1' 20 -- \
	  qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_pwdbad.img -nographic -net none
	! grep -a -q "KAM-KERNEL" $(BUILD)/test_pwdbad_x64.log

test-pwd-aa64: $(BUILD)/esp_pwd_aa64.img
	python3 tools/drive_boot.py $(BUILD)/test_pwd_aa64.log 90 'KAM-KERNEL-OK' 'kamboot\r' 55 -- \
	  qemu-system-aarch64 -M virt -cpu cortex-a72 -bios $(QEMU_AA64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_pwd_aa64.img -nographic -net none -device ramfb

test-pwddeny-aa64: $(BUILD)/esp_pwd_aa64.img
	python3 tools/drive_boot.py $(BUILD)/test_pwddeny_aa64.log 120 'access denied' 'wrong\r' 80 -- \
	  qemu-system-aarch64 -M virt -cpu cortex-a72 -bios $(QEMU_AA64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_pwd_aa64.img -nographic -net none -device ramfb

# --- Linux fixture (PE image that asks for what the EFI stub asks for)
$(BUILD)/vmlinuz_x64.o: src/linux/vmlinuz.c $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	$(CC_X64) $(CFLAGS) src/linux/vmlinuz.c -o $@

$(BUILD)/vmlinuz_aa64.o: src/linux/vmlinuz.c $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	$(CC_AA64) $(CFLAGS) src/linux/vmlinuz.c -o $@

$(BUILD)/vmlinuz-x64.bin: $(BUILD)/vmlinuz_x64.o
	$(LD_LLD) -flavor link -subsystem:efi_application -entry:vmlinuz_main \
	  -out:$@ $<

$(BUILD)/vmlinuz-aa64.bin: $(BUILD)/vmlinuz_aa64.o
	$(LD_LLD) -flavor link -subsystem:efi_application -entry:vmlinuz_main \
	  -out:$@ $<

$(BUILD)/test_initrd.img:
	printf 'KAM-INITRD-DATA' > $@

$(BUILD)/testcfg-linux.ini:
	@mkdir -p $(BUILD)
	printf '%s\n' '# KAM linux test config' 'timeout 1' 'default 1' '' \
	  '[linux]' 'label Test Linux Entry' 'path \KAM\VMLINUZ' \
	  'initrd \KAM\INITRD.IMG' 'cmdline kam-test console=ttyS0' > $@

$(BUILD)/esp_linux.img: uefi-x64 $(BUILD)/vmlinuz-x64.bin $(BUILD)/test_initrd.img $(BUILD)/testcfg-linux.ini
	python3 tools/mkesp.py --out $@ --force --x64 $(BUILD)/BOOTX64.EFI --startup-nsh \
	  --extra $(BUILD)/vmlinuz-x64.bin:KAM/VMLINUZ \
	  --extra $(BUILD)/test_initrd.img:KAM/INITRD.IMG \
	  --extra $(BUILD)/testcfg-linux.ini:KAM/KAM.INI

$(BUILD)/esp_linux_aa64.img: uefi-aa64 $(BUILD)/vmlinuz-aa64.bin $(BUILD)/test_initrd.img $(BUILD)/testcfg-linux.ini
	python3 tools/mkesp.py --out $@ --force --aa64 $(BUILD)/BOOTAA64.EFI --startup-nsh \
	  --extra $(BUILD)/vmlinuz-aa64.bin:KAM/VMLINUZ \
	  --extra $(BUILD)/test_initrd.img:KAM/INITRD.IMG \
	  --extra $(BUILD)/testcfg-linux.ini:KAM/KAM.INI

test-linux-x64: $(BUILD)/esp_linux.img
	python3 tools/drive_boot.py $(BUILD)/test_linux_x64.log 40 'KAM-LINUX-OK' '' 20 -- \
	  qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_linux.img -nographic -net none

test-linux-aa64: $(BUILD)/esp_linux_aa64.img
	python3 tools/drive_boot.py $(BUILD)/test_linux_aa64.log 90 'KAM-LINUX-OK' '' 55 -- \
	  qemu-system-aarch64 -M virt -cpu cortex-a72 -bios $(QEMU_AA64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_linux_aa64.img -nographic -net none -device ramfb

# --- A command line of 1500 characters has to arrive whole. One that is
# longer than a kernel takes is refused.
longcmd_esp = printf '%s\n' 'timeout 1' '[linux]' 'path \KAM\VMLINUZ' \
	  'initrd \KAM\INITRD.IMG' \
	  "cmdline kam-test console=ttyS0 $$(printf 'x%.0s' $$(seq 1 $(1))) kam-last" \
	  > $(BUILD)/testcfg-long$(1).ini && \
	python3 tools/mkesp.py --out $(BUILD)/esp_long$(1).img --force \
	  --x64 $(BUILD)/BOOTX64.EFI --startup-nsh \
	  --extra $(BUILD)/vmlinuz-x64.bin:KAM/VMLINUZ \
	  --extra $(BUILD)/test_initrd.img:KAM/INITRD.IMG \
	  --extra $(BUILD)/testcfg-long$(1).ini:KAM/KAM.INI
longcmd_run = python3 tools/drive_boot.py $(BUILD)/test_long$(1).log 40 $(2) '' 20 -- \
	  qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_long$(1).img -nographic -net none

test-longcmd-x64: uefi-x64 $(BUILD)/vmlinuz-x64.bin $(BUILD)/test_initrd.img
	$(call longcmd_esp,1500)
	$(call longcmd_run,1500,'KAM-LINUX-OK')
	$(call longcmd_esp,3000)
	$(call longcmd_run,3000,'command line is too long')
	! grep -a -q "KAM-LINUX" $(BUILD)/test_long3000.log

# --- A real distribution kernel. Not in test-all: the files are yours, e.g.
#   make test-linux-real-x64 KERNEL=vmlinuz-virt INITRD=initramfs-virt
# "Run /init" is printed by the kernel after it unpacked the initrd.
real_esp = printf '%s\n' 'timeout 1' '[linux]' 'label Real Linux' \
	  'path \KAM\VMLINUZ' 'initrd \KAM\INITRD.IMG' 'cmdline $(1)' \
	  > $(BUILD)/testcfg-real-$(2).ini && \
	python3 tools/mkesp.py --out $(BUILD)/esp_real_$(2).img --force \
	  --sectors 262144 $(3) --extra "$(KERNEL):KAM/VMLINUZ" \
	  --extra "$(INITRD):KAM/INITRD.IMG" \
	  --extra $(BUILD)/testcfg-real-$(2).ini:KAM/KAM.INI

test-linux-real-x64: uefi-x64
	$(call real_esp,console=ttyS0,x64,--x64 $(BUILD)/BOOTX64.EFI)
	python3 tools/drive_boot.py $(BUILD)/test_linux_real_x64.log 120 'Run /init as init process' '' 100 -- \
	  qemu-system-x86_64 -m 1024 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_real_x64.img -nographic -net none

test-linux-real-bios: $(BUILD)/mbr.bin $(BUILD)/stage2.bin
	$(call real_esp,console=ttyS0,bios,--superfloppy)
	python3 tools/mkusb.py --mbr $(BUILD)/mbr.bin --stage2 $(BUILD)/stage2.bin \
	  --esp $(BUILD)/esp_real_bios.img --out $(BUILD)/usb_real_bios.img
	python3 tools/drive_boot.py $(BUILD)/test_linux_real_bios.log 120 'Run /init as init process' '' 100 -- \
	  qemu-system-x86_64 -m 1024 \
	  -drive format=raw,file=$(BUILD)/usb_real_bios.img -nographic -net none

test-linux-real-aa64: uefi-aa64
	$(call real_esp,console=ttyAMA0,aa64,--aa64 $(BUILD)/BOOTAA64.EFI)
	python3 tools/drive_boot.py $(BUILD)/test_linux_real_aa64.log 120 'Run /init as init process' '' 100 -- \
	  qemu-system-aarch64 -M virt -cpu cortex-a72 -m 1024 -bios $(QEMU_AA64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_real_aa64.img -nographic -net none -device ramfb

# --- Bootable ISO (El Torito BIOS entry + UEFI FAT entry)
$(BUILD)/mbr_cd.bin: src/bios/mbr.asm
	@mkdir -p $(BUILD)
	nasm -f bin -DCDROM=1 $< -o $@

$(BUILD)/esp_cd.img: uefi-x64 kernel-x64
	python3 tools/mkesp.py --out $@ --force --sectors 16384 --superfloppy --x64 $(BUILD)/BOOTX64.EFI \
	  --extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF

$(BUILD)/cd.iso: $(BUILD)/stage2.bin $(BUILD)/mbr_cd.bin $(BUILD)/esp_cd.img
	python3 tools/mkiso.py --bootable --out $@ --stage2 $(BUILD)/stage2.bin \
	  --mbr $(BUILD)/mbr_cd.bin --efiimg $(BUILD)/esp_cd.img

test-cd-bios: $(BUILD)/cd.iso
	timeout 30 qemu-system-x86_64 -cdrom $(BUILD)/cd.iso -boot d \
	  -nographic -net none > $(BUILD)/test_cd_bios.log 2>&1; \
	grep -a -q "KAM-KERNEL-OK" $(BUILD)/test_cd_bios.log && \
	echo "PASS: BIOS El Torito boot reached the kernel" || \
	(echo "FAIL: no KAM-KERNEL from CD"; tr -d '\0' < $(BUILD)/test_cd_bios.log | tail -n 8; exit 1)

test-cd-efi: $(BUILD)/cd.iso
	python3 tools/drive_boot.py $(BUILD)/test_cd_efi.log 60 'KAM-KERNEL-OK' '' 30 -- \
	  qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive file=$(BUILD)/cd.iso,media=cdrom -nographic -net none

# --- Bootable USB stick (MBR + stage2 + one FAT volume for BIOS and UEFI)
$(BUILD)/esp_usb.img: uefi-x64 kernel-x64 hello-x64 $(BUILD)/bootlog.new
	python3 tools/mkesp.py --out $@ --force --superfloppy --x64 $(BUILD)/BOOTX64.EFI \
	  --extra $(BUILD)/bootlog.new:KAM/BOOT.LOG \
	  --extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/HELLOX64.EFI:KAM/HELLO.EFI

usb-img: $(BUILD)/usb.img
$(BUILD)/usb.img: $(BUILD)/mbr.bin $(BUILD)/stage2.bin $(BUILD)/esp_usb.img
	python3 tools/mkusb.py --mbr $(BUILD)/mbr.bin \
	  --stage2 $(BUILD)/stage2.bin --esp $(BUILD)/esp_usb.img --out $@

test-usb-bios: $(BUILD)/usb.img
	timeout 30 qemu-system-x86_64 -drive file=$(BUILD)/usb.img,format=raw,if=none,id=U \
	  -device qemu-xhci -device usb-storage,drive=U -boot order=d \
	  -nographic -net none > $(BUILD)/test_usb_bios.log 2>&1; \
	grep -a -q "KAM-KERNEL-OK" $(BUILD)/test_usb_bios.log && \
	echo "PASS: BIOS USB boot reached the kernel" || \
	(echo "FAIL: no KAM-KERNEL from USB"; tr -d '\0' < $(BUILD)/test_usb_bios.log | tail -n 8; exit 1)

test-usb-efi: $(BUILD)/usb.img
	python3 tools/drive_boot.py $(BUILD)/test_usb_efi.log 60 'KAM-KERNEL-OK' '' 30 -- \
	  qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive file=$(BUILD)/usb.img,format=raw,if=none,id=U \
	  -device qemu-xhci -device usb-storage,drive=U -nographic -net none

test-gop-x64: esp
	python3 tools/shot_boot.py $(BUILD)/test_gop_x64.log 40 -- \
	  qemu-system-x86_64 -drive if=pflash,format=raw,readonly=on,file=$(QEMU_X64_FW) \
	  -drive format=raw,snapshot=on,file=$(BUILD)/esp.img -nographic -net none

test-gop-aa64: uefi-aa64 kernel-aa64 hello-aa64 testiso
	python3 tools/mkesp.py --out $(BUILD)/esp_aa64.img --force --aa64 $(BUILD)/BOOTAA64.EFI --startup-nsh \
	  --extra $(BUILD)/kernel-aa64.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/HELLOAA64.EFI:KAM/HELLO.EFI \
	  --extra $(BUILD)/test.iso:KAM/TEST.ISO
	python3 tools/shot_boot.py $(BUILD)/test_gop_aa64.log 90 -- \
	  qemu-system-aarch64 -M virt -cpu cortex-a72 -bios $(QEMU_AA64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_aa64.img -nographic -net none -device ramfb

test-chain-aa64: uefi-aa64 kernel-aa64 hello-aa64
	python3 tools/mkesp.py --out $(BUILD)/esp_aa64.img --force --aa64 $(BUILD)/BOOTAA64.EFI --startup-nsh \
	  --extra $(BUILD)/kernel-aa64.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/HELLOAA64.EFI:KAM/HELLO.EFI
	python3 tools/drive_boot.py $(BUILD)/test_chain_aa64.log 90 'KAM-HELLO' '2' 55 -- \
	  qemu-system-aarch64 -M virt -cpu cortex-a72 -bios $(QEMU_AA64_FW) \
	  -drive format=raw,file=$(BUILD)/esp_aa64.img -nographic -net none -device ramfb

# --- Test kernel (ELF64, linked at 1MB, loaded by both paths)
$(BUILD)/kam_kernel_x64.o: src/kernel/kam_kernel.c $(KERN_HEADERS)
	@mkdir -p $(BUILD)
	$(CC_X64_LNX) $(KCFLAGS) src/kernel/kam_kernel.c -o $@

$(BUILD)/kam_kernel_aa64.o: src/kernel/kam_kernel.c $(KERN_HEADERS)
	@mkdir -p $(BUILD)
	$(CC_AA64_LNX) $(KCFLAGS) src/kernel/kam_kernel.c -o $@

kernel-x64: $(BUILD)/kernel-x64.elf
kernel-aa64: $(BUILD)/kernel-aa64.elf

$(BUILD)/kernel-x64.elf: $(BUILD)/kam_kernel_x64.o linker/kernel_x64.ld
	$(LD_LLD) -T linker/kernel_x64.ld -o $@ $(BUILD)/kam_kernel_x64.o

$(BUILD)/kernel-aa64.elf: $(BUILD)/kam_kernel_aa64.o linker/kernel_aa64.ld
	$(LD_LLD) -T linker/kernel_aa64.ld -o $@ $(BUILD)/kam_kernel_aa64.o

# --- BIOS stage2: trampoline (nasm, fixed 2KB) + core loader (fixed 0x8800)
# + main program (position independent)
BIOS_OBJS := $(patsubst %,$(BUILD)/%_bios.o,stage2_main disk linux config \
               entries menu sha256 fs blk part lvm ext xfs btrfs unpack json crypt luks unlock password keymap fat findbls bls \
               version \
               edit recovery state remember mem theme crypts ntfs exfat iso9660 udf grublex grubcfg isolive) $(THIRD_BIOS)
LOAD_OBJS := $(patsubst %,$(BUILD)/%_load.o,load disk)

$(BUILD)/%_load.o: src/bios/%.c $(BIOS_HEADERS)
	@mkdir -p $(BUILD)
	$(CC_BIOS) $(BCFLAGS) -fno-pic $< -o $@

$(BUILD)/%_bios.o: src/bios/%.c $(BIOS_HEADERS)
	@mkdir -p $(BUILD)
	$(CC_BIOS) $(BCFLAGS) -fpie $< -o $@

$(BUILD)/%_bios.o: src/core/%.c $(BIOS_HEADERS)
	@mkdir -p $(BUILD)
	$(CC_BIOS) $(BCFLAGS) -fpie $< -o $@

# The linker script checks the size.
$(BUILD)/load.elf: $(LOAD_OBJS) linker/bios_load.ld
	$(LD_LLD) -T linker/bios_load.ld -o $@ $(LOAD_OBJS)

link_core = $(LD_LLD) -pie --no-dynamic-linker -z norelro \
	  -T linker/bios_core.ld
$(BUILD)/core.elf: $(BIOS_OBJS) linker/bios_core.ld
	$(link_core) -o $@ $(BIOS_OBJS)

$(BUILD)/%.flat: $(BUILD)/%.elf
	$(LLVM_OBJCOPY) -O binary $< $@

$(BUILD)/stage2_tramp.bin: src/bios/stage2.asm
	@mkdir -p $(BUILD)
	nasm -f bin $< -o $@
	@sz=$$(wc -c < $@); test "$$sz" -eq 2048 || (echo "trampoline must be 2048: $$sz"; exit 1)

$(BUILD)/stage2.bin: $(BUILD)/stage2_tramp.bin $(BUILD)/load.flat \
  $(BUILD)/core.flat tools/mkstage2.py
	python3 tools/mkstage2.py --tramp $(BUILD)/stage2_tramp.bin \
	  --load $(BUILD)/load.flat --core $(BUILD)/core.flat --out $@

# A disk that only the BIOS path can start:
# $(call bios_disk,NAME,EXTRAS,OPTIONS OF MKUSB,STAGE2)
bios_disk = python3 tools/mkesp.py --out $(BUILD)/vol_$(1).img --force \
	  --superfloppy --sectors 16384 $(2) && \
	python3 tools/mkusb.py --mbr $(BUILD)/mbr.bin \
	  --stage2 $(BUILD)/$(or $(4),stage2.bin) \
	  --esp $(BUILD)/vol_$(1).img --out $(BUILD)/$(1).img $(3)

# Run it: $(call bios_run,NAME,EXPECT,KEYS)
bios_run = python3 tools/drive_boot.py $(BUILD)/test_$(1).log 25 $(2) '$(3)' 20 -- \
	  qemu-system-x86_64 -drive format=raw,file=$(BUILD)/$(1).img \
	  -nographic -net none

BIOS_PARTS := $(BUILD)/mbr.bin $(BUILD)/stage2.bin $(BUILD)/kernel-x64.elf

bios-img: $(BUILD)/bios.img
$(BUILD)/bios.img: $(BIOS_PARTS)
	$(call bios_disk,bios,--extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF)

test-bios: bios-img
	$(call bios_run,bios,'KAM-KERNEL-OK')

# A disk with a GUID partition table: stage2 has a partition of its own.
test-bios-gpt: $(BIOS_PARTS)
	$(call bios_disk,bios_gpt,--extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF,--gpt)
	$(call bios_run,bios_gpt,'KAM-KERNEL-OK')

# A main program far larger than the room below 1MB would be. The code comes
# before the padding, its constants after it.
$(BUILD)/stage2_big.bin: $(BUILD)/stage2.bin
	$(link_core) --defsym=KAM_PAD=700000 -o $(BUILD)/core_big.elf $(BIOS_OBJS)
	$(LLVM_OBJCOPY) -O binary $(BUILD)/core_big.elf $(BUILD)/core_big.flat
	python3 tools/mkstage2.py --tramp $(BUILD)/stage2_tramp.bin \
	  --load $(BUILD)/load.flat --core $(BUILD)/core_big.flat --out $@

# One changed byte in the middle of the main program stops the boot.
$(BUILD)/stage2_bad.bin: $(BUILD)/stage2.bin
	cp $< $@
	printf 'KAM' | dd of=$@ bs=1 seek=24000 conv=notrunc status=none

test-bios-core: $(BIOS_PARTS) $(BUILD)/stage2_big.bin $(BUILD)/stage2_bad.bin
	$(call bios_disk,bios_core,--extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF,,stage2_big.bin)
	$(call bios_run,bios_core,'KAM-KERNEL-OK')
	$(call bios_disk,bios_corebad,--extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF,,stage2_bad.bin)
	$(call bios_run,bios_corebad,'main program is damaged')
	! grep -a -q "KAM-KERNEL" $(BUILD)/test_bios_corebad.log

# The menu of testcfg.ini: its default entry is an EFI program, which the
# BIOS path must refuse before it shows the menu again.
test-bios-config: $(BIOS_PARTS) $(BUILD)/testcfg.ini
	$(call bios_disk,bios_cfg,--extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/testcfg.ini:KAM/KAM.INI)
	$(call bios_run,bios_cfg,'Select an entry.')
	grep -a -q "1) Test Kernel Entry" $(BUILD)/test_bios_cfg.log
	grep -a -q "this entry needs UEFI" $(BUILD)/test_bios_cfg.log
	$(call bios_run,bios_cfg,'KAM-KERNEL-OK',1)

# The same steps as test-menu-x64.
test-bios-menu: $(BIOS_PARTS) $(BUILD)/testcfg-menu.ini
	$(call bios_disk,bios_menu,--extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/testcfg-menu.ini:KAM/KAM.INI)
	python3 tools/expect_boot.py $(BUILD)/test_bios_menu.log 40 $(MENU_STEPS) -- \
	  qemu-system-x86_64 -drive format=raw,file=$(BUILD)/bios_menu.img \
	  -nographic -net none
	$(call shows_version,$(BUILD)/test_bios_menu.log)

# A kernel over 128KB under a long file name.
test-bios-bigfile: $(BIOS_PARTS) $(BUILD)/kernel-big.elf $(BUILD)/testcfg-big.ini
	$(call bios_disk,bios_big,\
	  --extra $(BUILD)/kernel-big.elf:KAM/a-kernel-with-a-really-long-file-name-6.18.2.elf \
	  --extra $(BUILD)/testcfg-big.ini:KAM/KAM.INI)
	$(call bios_run,bios_big,'KAM-KERNEL-OK')

# --- Linux on BIOS: a fixture with the header of a real kernel checks what
# the loader passes. The second one wants an address without enough free
# RAM: with 4GB installed the next free place is above 4GB.
$(BUILD)/bzimage_main.o: src/linux/bzimage_main.c $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	$(CC_X64_LNX) $(KCFLAGS) -fpie $< -o $@

$(BUILD)/bzpayload.elf: $(BUILD)/bzimage_main.o linker/bzimage.ld
	$(LD_LLD) -T linker/bzimage.ld -o $@ $<

$(BUILD)/bzimage.bin: src/linux/bzimage.asm $(BUILD)/bzpayload.flat
	nasm -f bin -DPAYLOAD='"$(BUILD)/bzpayload.flat"' $< -o $@

$(BUILD)/bzimage_high.bin: src/linux/bzimage.asm $(BUILD)/bzpayload.flat
	nasm -f bin -DPAYLOAD='"$(BUILD)/bzpayload.flat"' -DPREFER=0xBF000000 $< -o $@

# $(call bios_linux,NAME,KERNEL,KAM.INI)
bios_linux = $(call bios_disk,$(1),--extra $(BUILD)/$(2):KAM/VMLINUZ \
	  --extra $(BUILD)/test_initrd.img:KAM/INITRD.IMG \
	  --extra $(BUILD)/$(3):KAM/KAM.INI)

test-bios-linux: $(BIOS_PARTS) $(BUILD)/bzimage.bin $(BUILD)/bzimage_high.bin \
  $(BUILD)/test_initrd.img $(BUILD)/testcfg-linux.ini
	$(call bios_linux,bios_linux,bzimage.bin,testcfg-linux.ini)
	$(call bios_run,bios_linux,'KAM-LINUX-OK')
	grep -a -q "KAM-LINUX at MB 16" $(BUILD)/test_bios_linux.log
	$(call bios_linux,bios_linuxhigh,bzimage_high.bin,testcfg-linux.ini)
	python3 tools/drive_boot.py $(BUILD)/test_bios_linuxhigh.log 25 \
	  'KAM-LINUX-OK' '' 20 -- qemu-system-x86_64 -m 4096 \
	  -drive format=raw,file=$(BUILD)/bios_linuxhigh.img -nographic -net none
	grep -a -q "KAM-LINUX at MB 4096" $(BUILD)/test_bios_linuxhigh.log

# Files that cannot start lead back to the menu with the reason, and a good
# entry still starts after that. Its command line has the 2047 characters
# that the kernel takes, the one of entry 3 has one more.
$(BUILD)/testcfg-badlinux.ini:
	@mkdir -p $(BUILD)
	printf '%s\n' 'timeout 30' \
	  '[linux]' 'label No kernel' 'path \KAM\INITRD.IMG' \
	  '[linux]' 'label No initrd' 'path \KAM\VMLINUZ' 'initrd \KAM\NO.IMG' \
	  '[linux]' 'label Too long' 'path \KAM\VMLINUZ' \
	  "cmdline $$(printf 'x%.0s' $$(seq 1 2048))" \
	  '[linux]' 'label Longest' 'path \KAM\VMLINUZ' 'initrd \KAM\INITRD.IMG' \
	  "cmdline kam-test console=ttyS0 $$(printf 'x%.0s' $$(seq 1 2015)) kam-last" \
	  > $@

test-bios-badlinux: $(BIOS_PARTS) $(BUILD)/bzimage.bin \
  $(BUILD)/test_initrd.img $(BUILD)/testcfg-badlinux.ini
	$(call bios_linux,bios_badlinux,bzimage.bin,testcfg-badlinux.ini)
	python3 tools/expect_boot.py $(BUILD)/test_bios_badlinux.log 40 \
	  'Longest' '1' 'not a Linux kernel' '2' 'initrd file missing' '3' \
	  'command line is too long' '4' 'KAM-LINUX-OK' -- \
	  qemu-system-x86_64 -drive format=raw,file=$(BUILD)/bios_badlinux.img \
	  -nographic -net none
	grep -a -q "command line characters: 2047" $(BUILD)/test_bios_badlinux.log

test-bios-pwd: $(BIOS_PARTS) $(BUILD)/testpwd.ini
	$(call bios_disk,bios_pwd,--extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/testpwd.ini:KAM/KAM.INI)
	$(call bios_run,bios_pwd,'KAM-KERNEL-OK',kamboot\r)
	$(call bios_run,bios_pwd,'access denied',wrong\r)
	! grep -a -q "KAM-KERNEL" $(BUILD)/test_bios_pwd.log

test-bios-pwdbad: $(BIOS_PARTS) $(BUILD)/testpwdbad.ini
	$(call bios_disk,bios_pwdbad,--extra $(BUILD)/kernel-x64.elf:KAM/KERNEL.ELF \
	  --extra $(BUILD)/testpwdbad.ini:KAM/KAM.INI)
	$(call bios_run,bios_pwdbad,'password setting is broken',1)
	! grep -a -q "KAM-KERNEL" $(BUILD)/test_bios_pwdbad.log

# Kernels the BIOS path must refuse, one per rule: below 1MB (free RAM,
# but the loader lives there), and an address without RAM (128MB installed).
# With enough RAM a kernel above 1GB starts, and so does one above 4GB.
badaddr_low := 0x60000
badaddr_noram := 0x10000000
badaddr_1gb := 0x50000000
badaddr_4gb := 0x110000000

$(BUILD)/bios_bad_%.img: $(BIOS_PARTS)
	$(LD_LLD) -T linker/kernel_x64.ld --defsym=KAM_BASE=$(badaddr_$*) \
	  -o $(BUILD)/kernel_bad_$*.elf $(BUILD)/kam_kernel_x64.o
	$(call bios_disk,bios_bad_$*,--extra $(BUILD)/kernel_bad_$*.elf:KAM/KERNEL.ELF)

bios_refuses = python3 tools/drive_boot.py $(BUILD)/test_bios_bad_$(1).log 20 \
	  'kernel does not fit in free RAM' '' 1 -- \
	  qemu-system-x86_64 -m $(2) -drive format=raw,file=$(BUILD)/bios_bad_$(1).img \
	  -nographic -net none && \
	! grep -a -q -e "jumping" -e "KAM-KERNEL" $(BUILD)/test_bios_bad_$(1).log

# $(call bios_starts,NAME,MB OF RAM)
bios_starts = python3 tools/drive_boot.py $(BUILD)/test_bios_bad_$(1).log 25 \
	  'KAM-KERNEL-OK' '' 1 -- \
	  qemu-system-x86_64 -m $(2) -drive format=raw,file=$(BUILD)/bios_bad_$(1).img \
	  -nographic -net none

test-bios-badaddr: $(BUILD)/bios_bad_low.img $(BUILD)/bios_bad_noram.img
	$(call bios_refuses,low,128)
	$(call bios_refuses,noram,128)

test-bios-highram: $(BUILD)/bios_bad_1gb.img $(BUILD)/bios_bad_4gb.img
	$(call bios_starts,1gb,2048)
	$(call bios_starts,4gb,6144)

# A memory map with more entries than fit stops the boot: this loader has
# room for two, and the BIOS of the test machine reports more.
$(BUILD)/bios_smallmap.img: bios-img
	nasm -f bin -DE820_MAX=2 src/bios/stage2.asm -o $(BUILD)/tramp_smallmap.bin
	cp $(BUILD)/bios.img $@
	dd if=$(BUILD)/tramp_smallmap.bin of=$@ bs=512 seek=1 conv=notrunc status=none

test-bios-bigmap: $(BUILD)/bios_smallmap.img
	python3 tools/drive_boot.py $(BUILD)/test_bios_bigmap.log 20 \
	  'memory map has too many ranges' '' 1 -- \
	  qemu-system-x86_64 -drive format=raw,file=$(BUILD)/bios_smallmap.img \
	  -nographic -net none
	! grep -a -q "KAM-KERNEL" $(BUILD)/test_bios_bigmap.log

# A CPU without long mode gets a message, not a reset loop.
test-bios-32bit: bios-img
	python3 tools/drive_boot.py $(BUILD)/test_bios_32bit.log 20 'no 64-bit CPU' '' 1 -- \
	  qemu-system-x86_64 -cpu qemu32 -drive format=raw,file=$(BUILD)/bios.img \
	  -nographic -net none

include secboot.mk
include fstest.mk
include lukstest.mk
include keytest.mk
include blstest.mk
include edittest.mk
include insttest.mk
include statetest.mk
include logtest.mk
include isotest.mk
include winiso.mk
include themetest.mk

clean:
	rm -rf $(BUILD)
