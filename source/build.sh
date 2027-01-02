#!/bin/bash
set -eu
cd "$(dirname "$0")"
# The release includes i686, x86-64 and Pi 4. EFI-only builds are for development.
profile=()
crypto=()
case "$#:${1:-}" in
  0:) D=${BUILD_DIR:-build}; profile=(-DNATIVE_PORTABLE=1); crypto=(--i686) ;;
  1:--dell-debug) D=${BUILD_DIR:-build/dell-debug} ;;
  *) echo "Usage: bash build.sh [--dell-debug]" >&2; exit 2 ;;
esac
trace=()
bench=()
if [[ ${NATIVE_INT8:-0} == 1 ]]; then
    [[ $# == 1 ]] || { echo "INT8 benchmarking requires --dell-debug" >&2; exit 2; }
    bench=(-DNATIVE_INT8=1)
fi
if [[ ${NATIVE_TRACE:-0} == 1 ]]; then
    [[ $# == 1 ]] || { echo "Tracing requires --dell-debug" >&2; exit 2; }
    trace=(-DNATIVE_TRACE=1)
fi
if (($#==0)); then
    : "${LIMINE_DIR:?Set LIMINE_DIR to the Limine binary distribution. See GUIDE.md}"
fi
P=${EFI_PREFIX:-/usr}
I="$P/include/efi"
L="$P/lib"
mkdir -p "$D"
bash version.sh "$D"
bash apps/build.sh "$D"
if [[ ${NATIVE_TINYCC:-1} == 1 ]]; then
    bash dev/tiny/build.sh "$D"
    profile+=(-DNATIVE_TINYCC=1)
fi
bash network/https/build.sh "$D" "${crypto[@]}"
bash network/build.sh "$D" "${profile[@]}" "${bench[@]}"
freestanding=(-mno-red-zone -fpic -ffreestanding)
source drivers/build.sh
build_drivers x86_64 "$D/drivers64" "${profile[@]}" "${freestanding[@]}" -O2
gcc "${freestanding[@]}" "${profile[@]}" -O2 -c core/runtime.c -o "$D/runtime.o"
native_flags=("${freestanding[@]}" "${bench[@]}" -fno-stack-protector -O3 -Wall -Wextra -Werror)
for unit in worker simd; do
  gcc "${native_flags[@]}" -c "core/cpu/$unit.c" -o "$D/$unit.o"
done
for unit in core/cpu/speed core/interrupts/irq boot/x86/stack; do
  gcc "${trace[@]}" -c "$unit.S" -o "$D/${unit##*/}.o"
done
name=native
platform=("${profile[@]}" -I. -I"$D" -I"$I" -I"$I/x86_64" -DGNU_EFI_USE_MS_ABI -fshort-wchar
          -fno-stack-check -maccumulate-outgoing-args -fdata-sections)
libs=("${driver_objects[@]}" "$D/runtime.o" "$D/stack.o" "$D/speed.o" "$D/worker.o" "$D/simd.o" "$D/irq.o" "$D/libnetwork.a" "$D/radio64.o" "$D/digest.o" "$D/https.o" "$D/libbearssl.a")
if (($#==0)); then
    BUILD_DIR="$D" bash boards/raspberry-pi-4/build.sh
    BUILD_DIR="$D" bash boards/orange-pi-5-plus/build.sh
    source boot/x86/multiboot/build.sh
    BUILD_DIR="$D" bash media/pack.sh --pack-only
    exit 0
fi
gcc "${native_flags[@]}" "${platform[@]}" "${trace[@]}" -g -c "$name.c" -o "$D/$name.o"
# The ELF is a link intermediate. Nothing imports from the EFI image.
# Keep local names in the debug file and drop the unused export table.
echo '{ local: *; };' > "$D/private.map"
ld --version-script="$D/private.map" -nostdlib -znocombreloc -T "$L/elf_x86_64_efi.lds" -shared -Bsymbolic \
  --gc-sections --no-undefined --wrap=memcpy "$L/crt0-efi-x86_64.o" "$D/$name.o" "${libs[@]}" -L"$L" -lefi -lgnuefi "$(gcc -print-libgcc-file-name)" -o "$D/$name.so"
# Keep the full symbols in native.so for debugging, outside the boot image.
objcopy --strip-all -j .text -j .sdata -j .data -j .dynamic -j .dynsym -j .rel -j .rela -j .reloc \
  -j .rodata -j .dynstr --output-target=efi-app-x86_64 "$D/$name.so" "$D/$name.efi"
file "$D/$name.efi"
