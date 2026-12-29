#!/bin/sh
# mkwinfixtures.sh: make tests/images/iso-windows.img.xz, a disc that is built
# as the setup disc of Windows: UDF, boot images for BIOS and UEFI, and WIM
# files. It has no file of Microsoft. Run it in a container only for a change:
#   docker run --rm -v "$PWD/tests:/tests" debian:13 sh /tests/mkwinfixtures.sh
set -eu

apt-get -qq update
apt-get -qq install -y genisoimage wimtools python3-minimal xz-utils >/dev/null
work=$(mktemp -d)
python3 -B /tests/fixture_tree.py "$work" windows
wimcapture "$work/pe" "$work/disc/sources/boot.wim" "Windows PE" \
    --compress=LZX --quiet
wimcapture "$work/setup" "$work/setup.wim" "Windows Setup" \
    --compress=LZX --quiet
wimexport "$work/setup.wim" 1 "$work/disc/sources/boot.wim" --boot --quiet
wiminfo "$work/disc/sources/boot.wim"
genisoimage -quiet -udf -iso-level 4 -V 'KAM_WINDOWS' \
    -b boot/etfsboot.com -no-emul-boot -boot-load-size 8 \
    -eltorito-alt-boot -e efi/microsoft/boot/efisys.bin -no-emul-boot \
    -o "$work/iso-windows.img" "$work/disc"
xz -9e -T1 "$work/iso-windows.img"
cp "$work/iso-windows.img.xz" /tests/images/
ls -l /tests/images/iso-windows.img.xz
