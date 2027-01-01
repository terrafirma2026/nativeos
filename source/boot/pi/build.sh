#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
out=${BUILD_DIR:-build}/pi
mkdir -p "$out"
fdt=${DTC_DIR:-$HOME/.cache/nativeos/pi-tools/dtc-1.7.2}/libfdt
headers=${ARM_HEADERS:-/usr/aarch64-linux-gnu/include}
bash version.sh "$out"
flags=(--target=aarch64-linux-gnu -mcpu=cortex-a72 -mgeneral-regs-only -mno-outline-atomics -mstrict-align
    -ffreestanding -fno-pic -fno-stack-protector -fshort-wchar -O2 -ffunction-sections -fdata-sections
    -isystem "$headers" -I. -I"$out" -I"$fdt" -DNATIVE_PORTABLE -DNATIVE_PI -DNATIVE_FAT_ONLY)
bash network/build.sh "$out" --arm64 "${flags[@]}"
# Only leaf pixel operations may use SIMD. All IRQ and stack-switch code stays integer-only.
clang --target=aarch64-linux-gnu -mcpu=cortex-a72 -ffreestanding -fno-stack-protector -O3 \
    -c display/neon.c -o "$out/neon.o"
objects=("$out/neon.o")
for src in boot/pi/{entry.S,board.c,desktop.c} core/runtime.c drivers/usb/device/registry.c filesystem/{workspace,fatfs/ff}.c "$fdt"/{fdt,fdt_ro,fdt_addresses}.c; do
    obj="$out/$(basename "${src%.*}").o"
    objects+=("$obj")
    clang "${flags[@]}" -c "$src" -o "$obj"
done
ld.lld -T boot/pi/link.ld --gc-sections -o "$out/native.elf" "${objects[@]}" "$out/libnetwork.a"
llvm-objcopy -O binary "$out/native.elf" "$out/kernel8.img"
