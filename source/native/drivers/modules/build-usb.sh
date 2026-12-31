#!/bin/bash
# Compile one freestanding C driver against NRD1. No OS imports.
set -eu
if [ "$#" != 3 ]; then echo "Usage: bash $0 {i686|aarch64|x86_64} source.c output" >&2; exit 2; fi
case "$1" in
  i686) target=i686-none-elf; flags=(-march=i686 -mno-sse -mno-sse2); tag=0x3233584e; ext=nx32;;
  aarch64) target=aarch64-none-elf; flags=(-mcpu=cortex-a72 -mgeneral-regs-only -mstrict-align); tag=0x4141584e; ext=nxaa;;
  x86_64) target=x86_64-none-elf; flags=(-mno-red-zone -mgeneral-regs-only); tag=0x3436584e; ext=nx64;;
  *) echo "Unsupported CPU $1" >&2; exit 2;;
esac
[[ "$3" == *."$ext" ]] || { echo "Use a .$ext filename" >&2; exit 2; }
dir=$(cd "$(dirname "$0")"; pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
clang --target="$target" "${flags[@]}" -Oz -std=c11 -ffreestanding -fpie -fvisibility=hidden \
  -fno-stack-protector -fno-unwind-tables -fno-asynchronous-unwind-tables -fno-builtin \
  -I"$dir/../../dev/tiny/include" -c "$2" -o "$tmp/driver.o"
ld.lld -pie --no-dynamic-linker --no-undefined --defsym=tag="$tag" -T "$dir/usb.ld" \
  "$tmp/driver.o" -o "$tmp/driver.elf"
llvm-objcopy -O binary -j .code -j .initdata "$tmp/driver.elf" "$3"
