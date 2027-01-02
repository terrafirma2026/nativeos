#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
for driver in dwc2 dwc3; do
clang --target=aarch64-linux-gnu -mcpu=cortex-a55 -mgeneral-regs-only -mstrict-align \
    -ffreestanding -nostdlib -fno-pic -fuse-ld=lld -static -O2 -Wall -Werror \
    -isystem "${ARM_HEADERS:-/usr/aarch64-linux-gnu/include}" -I. -DNATIVE_PORTABLE -DUSB_ARM_TEST \
    -Wl,-Ttext=0x40080000 "tests/usb/${driver}_test.c" drivers/usb/device/registry.c core/runtime.c -o "$tmp/test.elf"
timeout -k 2 15 qemu-system-aarch64 -M virt -cpu cortex-a55 -m 128M -display none -nodefaults \
    -semihosting -kernel "$tmp/test.elf"
done
