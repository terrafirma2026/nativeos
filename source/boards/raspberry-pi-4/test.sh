#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
fw=${PI_FIRMWARE:-$HOME/.cache/nativeos/pi4-fw-5ae53961}
out=${BUILD_DIR:-build}/pi
mkdir -p "$out"
cc -I. -Wall -Werror tests/usb/dwc2_test.c drivers/usb/device/registry.c -o "$out/dwc2_test"
"$out/dwc2_test"
cc -Wall -Werror boards/raspberry-pi-4/register_test.c -o "$out/register_test"
"$out/register_test"
cc -Wall -Werror boot/arm64/tree_test.c -lfdt -o "$out/arm_tree_test"
"$out/arm_tree_test"
cc -Wall -Werror boards/raspberry-pi-4/tree_test.c -lfdt -o "$out/tree_test"
"$out/tree_test" "$fw"/bcm2711-rpi-4-b.dtb
timeout -k 5 240 python3 -B -u boards/raspberry-pi-4/check.py "$@"
