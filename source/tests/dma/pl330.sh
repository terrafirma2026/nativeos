#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
clang --target=arm-none-eabi -mcpu=cortex-a9 -marm -mfloat-abi=soft -mstrict-align \
    -O2 -Wall -Werror -ffreestanding -nostdlib -fuse-ld=lld -I. \
    -Wl,-Ttext=0x20000 tests/dma/pl330_arm.c -o "$tmp/test.elf"
timeout -k 2 15 qemu-system-aarch64 -M xilinx-zynq-a9 -m 128M -display none -nodefaults \
    -semihosting -global pl330.INS=3 -global pl330.PNS=3 -kernel "$tmp/test.elf"
