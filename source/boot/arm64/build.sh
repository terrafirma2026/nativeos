#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
board=$(realpath "$1")
cpu=$2
out=$3
image=$4
shift 4
mkdir -p "$out"
fdt=${DTC_DIR:-$HOME/.cache/nativeos/pi-tools/dtc-1.7.2}/libfdt
headers=${ARM_HEADERS:-/usr/aarch64-linux-gnu/include}
bash version.sh "$out"
flags=("$@" --target=aarch64-linux-gnu -mcpu="$cpu" -mgeneral-regs-only -mno-outline-atomics -mstrict-align
    -ffreestanding -fno-pic -fno-stack-protector -fshort-wchar -O2 -ffunction-sections -fdata-sections
    -isystem "$headers" -I. -I"$out" -I"$fdt" -DNATIVE_PORTABLE -iquote "$board" -DNATIVE_ARM64 -DNATIVE_FAT_ONLY)
bash network/build.sh "$out" --arm64 "$board" "${flags[@]}"
# Only leaf pixel operations may use SIMD. All IRQ and stack-switch code stays integer-only.
clang --target=aarch64-linux-gnu -mcpu="$cpu" -ffreestanding -fno-stack-protector -O3 \
    -c display/neon.c -o "$out/neon.o"
objects=("$out/neon.o")
for src in boot/arm64/{entry.S,desktop.c} "$board/board.c" core/runtime.c drivers/usb/device/registry.c filesystem/{workspace,fatfs/ff}.c "$fdt"/{fdt,fdt_ro,fdt_addresses}.c; do
    obj="$out/$(basename "${src%.*}").o"
    objects+=("$obj")
    clang "${flags[@]}" -c "$src" -o "$obj"
done
clang -E -P -x c "$@" -iquote "$board" boot/arm64/link.ld -o "$out/link.ld"
ld.lld -T "$out/link.ld" --gc-sections -o "$out/native.elf" "${objects[@]}" "$out/libnetwork.a"
llvm-objcopy -O binary "$out/native.elf" "$out/$image"
