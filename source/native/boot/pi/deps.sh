#!/bin/bash
# Fetch the upstream board files and portable device-tree reader into a user cache.
set -euo pipefail
dtc=${DTC_DIR:-$HOME/.cache/nativeos/pi-tools/dtc-1.7.2}
fw=${PI_FIRMWARE:-$HOME/.cache/nativeos/pi4-fw-5ae53961}
rev=5ae53961ff9a22870b45df22d8461469aedc939f
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
if [[ ! -d "$dtc" ]]; then
    curl -fsSL --retry 3 https://codeload.github.com/dgibson/dtc/tar.gz/refs/tags/v1.7.2 -o "$tmp/dtc.tar.gz"
    tar -xzf "$tmp/dtc.tar.gz" -C "$tmp"
    mkdir -p "$(dirname "$dtc")"
    mv -T "$tmp/dtc-1.7.2" "$dtc"
fi
mkdir -p "$fw/overlays"
for file in bcm2711-rpi-4-b.dtb start4.elf fixup4.dat LICENCE.broadcom overlays/{disable-bt,dwc2}.dtbo; do
    [[ -s "$fw/$file" ]] && continue
    curl -fsSL --retry 3 "https://raw.githubusercontent.com/raspberrypi/firmware/$rev/boot/$file" -o "$tmp/asset"
    mv "$tmp/asset" "$fw/$file"
done
