#!/bin/bash
# Build a new card image using regular files only. No loop devices or mounts.
set -euo pipefail
if (( $# )); then
    [[ $# == 2 && -f "$1" && ! -e "$2" && ! -L "$2" ]] || {
        echo 'Usage: bash media.sh NativeOS.iso NEW-CARD.img' >&2; exit 2;
    }
    dest=$2
else
    cd "$(dirname "$0")/../.."
    out=${BUILD_DIR:-build}/pi
    dest="$out/NativeOS-Pi4.img"
fi
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
mkfs.fat -C -F32 -n NATIVEBOOT "$tmp/boot.fat" 65536 >/dev/null
if (( $# )); then
    # Reuse the payload shipped on the ISO, including firmware and notices.
    xorriso -osirrox on -indev "$1" -extract /esp.img "$tmp/esp.img"
    mkdir "$tmp/boot"
    mcopy -si "$tmp/esp.img" '::*' "$tmp/boot/"
    [[ -s "$tmp/boot/kernel8.img" && -s "$tmp/boot/start4.elf" ]]
    for path in EFI opi5plus boot.scr native.scr menu.bin host.img host.cpio; do
        if [[ -e "$tmp/boot/$path" ]]; then mv "$tmp/boot/$path" "$tmp/"; fi
    done
    sed -i 's/^kernel=menu.bin$/kernel=kernel8.img/' "$tmp/boot/config.txt"
else
    source boards/raspberry-pi-4/bootfs.sh
    pi_boot_tree "$tmp/boot" "$out"
fi
echo native.workspace=sd >"$tmp/boot/cmdline.txt"
mcopy -si "$tmp/boot.fat" "$tmp"/boot/* ::/
mkfs.fat -C -F32 -n NATIVEPI "$tmp/data.fat" 131072 >/dev/null
mmd -i "$tmp/data.fat" ::workspace
img="$tmp/NativeOS-Pi4.img"
truncate -s 256M "$img"
sfdisk --quiet "$img" <<EOF
label: dos
start=2048, size=131072, type=c, bootable
start=133120, size=262144, type=c
EOF
printf 'NativeOS Pi v1' | dd of="$img" bs=1 seek=384 conv=notrunc status=none
dd if="$tmp/boot.fat" of="$img" bs=1M seek=1 conv=notrunc,sparse status=none
dd if="$tmp/data.fat" of="$img" bs=1M seek=65 conv=notrunc,sparse status=none
if (( $# )); then
    dd if="$img" of="$dest" bs=1M conv=sparse,excl status=none
else
    cp --sparse=always "$img" "$dest"
fi
