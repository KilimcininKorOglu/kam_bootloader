# Tests of KAM on the disk of an installed system, included by the Makefile.

# --- The ESP of a Linux system with KAM in a directory of its own, next to
# a copy of shim. Only the programs that lead to another system are in the
# menu: the shim of the distribution, but neither the one that starts KAM
# nor the helpers of shim, which change the boot entries of the firmware.
# Fedora adds the programs for 32-bit firmware, which this one cannot start.
$(BUILD)/STARTX64.EFI: src/uefi/start.c $(KAM_HEADERS)
	@mkdir -p $(BUILD)
	$(CC_X64) $(CFLAGS) src/uefi/start.c -o $(BUILD)/start_x64.o
	$(LD_LLD) -flavor link -subsystem:efi_application -entry:start_main \
	  -out:$@ $(BUILD)/start_x64.o

$(BUILD)/esp_installed.img: uefi-x64 hello-x64 $(BUILD)/HELLO2X64.EFI \
  $(BUILD)/STARTX64.EFI
	python3 tools/mkesp.py --out $@ --force --sectors 32768 \
	  --x64 $(BUILD)/STARTX64.EFI \
	  --extra $(BUILD)/BOOTX64.EFI:EFI/KAM/grubx64.efi \
	  --extra $(BUILD)/HELLOX64.EFI:EFI/KAM/shimx64.efi \
	  --extra $(BUILD)/HELLOX64.EFI:EFI/KAM/mmx64.efi \
	  --extra $(BUILD)/HELLOX64.EFI:EFI/debian/fbx64.efi \
	  --extra $(BUILD)/HELLOX64.EFI:EFI/debian/grubia32.efi \
	  --extra $(BUILD)/HELLO2X64.EFI:EFI/debian/shimx64.efi

test-installed-x64: $(BUILD)/esp_installed.img
	python3 tools/expect_boot.py $(BUILD)/test_installed_x64.log 90 \
	  'Booting 1 in' '1' 'KAM-HELLO2' -- $(BLS_QEMU_x64) \
	  -drive format=raw,file=$(BUILD)/esp_installed.img -nographic -net none
	! grep -a -q -i -e "2) " -e "fbx64" $(BUILD)/test_installed_x64.log

# --- The installer, in a real Debian or Ubuntu. Not part of test-all, because it needs
# a system image and packages (see tests/test_install.py):
#   make test-install IMAGE=debian-13-genericcloud-amd64.raw PACKAGES=debs
# CASES picks some of: mbr bios xfs lvm btrfs luks luksuefi lukslvm
# uefi refuse secboot.
QEMU_X64_VARS ?= /opt/homebrew/share/qemu/edk2-i386-vars.fd
test-install: packages-deb $(SHIM)/OVMF_VARS_4M.ms.fd
	python3 tests/test_install.py --image $(IMAGE) --packages $(PACKAGES) \
	  --build $(BUILD) \
	  --kam $(PKG)/kam-bootloader_$(VERSION)_all.deb --firmware $(QEMU_X64_FW) --vars $(QEMU_X64_VARS) \
	  --e2fsprogs $(dir $(MKE2FS)) $(CASES)

# --- The licence texts of the foreign code in a release. Publish the file
# beside the images, the packages hold it.
licenses: $(SHIM)/doc/copyright
	python3 tools/licenses.py --out $(BUILD)/THIRD_PARTY_LICENSES.txt \
	  --third-party third_party --add shim $(SHIM_VERSION) $<
.PHONY: licenses

# --- Packages for Linux: make packages. The rpm needs rpmbuild.
PKG := $(BUILD)/packages
packages-deb: uefi-x64 uefi-aa64 $(BUILD)/mbr.bin $(BUILD)/stage2.bin \
  $(SHIM)/shimx64.efi.signed $(SHIM)/shimaa64.efi.signed licenses
	python3 tools/mkpkg.py --version $(VERSION) --build $(BUILD) --out $(PKG)

packages: packages-deb
	rpmbuild -bb --quiet --define "kam_version $(VERSION)" \
	  --define "_sourcedir $(abspath $(PKG))" \
	  --define "_rpmdir $(abspath $(PKG))" \
	  --define "_rpmfilename %%{NAME}-%%{VERSION}.noarch.rpm" \
	  --define "_topdir $(abspath $(BUILD))/rpmbuild" \
	  install/kam-bootloader.spec

# --- The scripts are plain POSIX sh.
check-install:
	shellcheck -s sh install/kam-install install/kernel-hook

.PHONY: test-installed-x64 test-install check-install \
  packages packages-deb
