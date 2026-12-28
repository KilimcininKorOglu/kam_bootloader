#!/bin/sh
# mkisofixtures.sh: make the ISO images in tests/images with the real tools.
# Run it in a container only for a new image or a change of fixture_tree.py:
#   docker run --rm -v "$PWD/tests:/tests" debian:13 sh /tests/mkisofixtures.sh
set -eu

apt-get -qq update
apt-get -qq install -y xorriso genisoimage python3-minimal xz-utils >/dev/null
work=$(mktemp -d)
for tree in full small live; do
    mkdir "$work/$tree"
    python3 -B /tests/fixture_tree.py "$work/$tree" "$tree"
done

# Names and links of Rock Ridge, from both tools.
xorriso -as mkisofs -quiet -R -J -joliet-long -V 'my label' \
    -o "$work/iso-rock.img" "$work/full"
xorriso -as mkisofs -quiet -R -J -V 'KAM_LIVE' \
    -b live/bios.img -no-emul-boot -boot-load-size 4 \
    -eltorito-alt-boot -e live/efi.img -no-emul-boot \
    -o "$work/iso-live.img" "$work/live"
# genisoimage never ends on a link of 800 bytes.
rm "$work/small/long"
genisoimage -quiet -R -V 'my label' -o "$work/iso-rock2.img" "$work/small"
# Without Rock Ridge the images have no links.
genisoimage -quiet -J -joliet-long -V 'my label' \
    -o "$work/iso-joliet.img" "$work/small"
genisoimage -quiet -iso-level 4 -V 'my label' \
    -o "$work/iso-plain.img" "$work/small"
for image in "$work"/*.img; do
    xz -9e -T1 "$image"
    cp "$image.xz" /tests/images/
done
