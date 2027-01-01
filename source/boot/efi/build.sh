#!/bin/bash
# Called from the directory of the standalone EFI application.
set -eu
name=$1
P=${EFI_PREFIX:-/usr}
I="$P/include/efi"
L="$P/lib"
D="${BUILD_DIR:-build}"
mkdir -p "$D"
gcc -I"$D" -I"$I" -I"$I/x86_64" -DGNU_EFI_USE_MS_ABI -ffreestanding -fpic -fshort-wchar \
  -fno-stack-protector -fno-stack-check -mno-red-zone -maccumulate-outgoing-args \
  -Wall -Wextra -Werror "$2" -g -c "$name.c" -o "$D/$name.o"
ld -nostdlib -znocombreloc -T "$L/elf_x86_64_efi.lds" -shared -Bsymbolic \
  --no-undefined "$L/crt0-efi-x86_64.o" "$D/$name.o" -L"$L" -lefi -lgnuefi -o "$D/$name.so"
objcopy -j .text -j .sdata -j .data -j .dynamic -j .dynsym -j .rel -j .rela -j .reloc \
  -j .rodata -j .dynstr --output-target=efi-app-x86_64 "$D/$name.so" "$D/$name.efi"
file "$D/$name.efi"
