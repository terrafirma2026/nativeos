#!/bin/bash
# Repack all targets. PC offline updates still use the two x86 payloads.
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ $# != 1 || $1 != --pack-only ]]; then
    echo "Use bash build.sh to build NativeOS.iso or bash media/pack.sh --pack-only to repack." >&2
    exit 2
fi
if [[ -n ${NATIVE_SB_KEY:-}${NATIVE_SB_CERT:-} ]]; then
    echo "NativeOS.iso does not support Secure Boot signing" >&2
    exit 1
fi
out=${BUILD_DIR:-build}
loader=${LIMINE_DIR:?Set LIMINE_DIR to the Limine binary distribution}
export NATIVE_DEBUG_ROOT="${NATIVE_DEBUG_ROOT:-$HOME/.cache/nativeos/alpine}"
if [[ ! -s "$NATIVE_DEBUG_ROOT/packages.txt" || ! -x "$NATIVE_DEBUG_ROOT/usr/sbin/ntfsresize" ]]; then
    echo "Prepare a fresh Install and Debug root with media/debug/deps.sh. Set NATIVE_DEBUG_ROOT to that directory." >&2
    exit 1
fi
test -s packages/seed/native.cat
python3 -B packages/catalog.py verify packages/seed/native.cat
cmp packages/seed/native.cat ../docs/catalog/native.cat
for cpu in ia-32 x86-64; do
    test -s "$out/native-$cpu.elf" || { echo "Missing $cpu desktop. Run bash build.sh first." >&2; exit 1; }
done
test -s "$out/pi/kernel8.img" || { echo "Missing Pi 4 desktop. Run bash build.sh first." >&2; exit 1; }
test -s "$out/opi5plus/native.img" || { echo "Missing Orange Pi 5 Plus desktop. Run bash build.sh first." >&2; exit 1; }
source media/universal.sh
fsck.fat -n "$iso/esp.img"
cp "$tmp/NativeOS.iso" "$out/NativeOS.iso"
