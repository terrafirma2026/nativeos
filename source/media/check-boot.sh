#!/bin/bash
# Chainload an isolated test application at the Windows boot path.
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
t=$(mktemp -d)
trap 'rm -rf -- "$t"' EXIT
out=${BUILD_DIR:-build}
efi=${EFI_PREFIX:-/usr}
release="$out/NativeOS.iso"
export TEST_LOADER="$t/fixture.efi"
cat >"$t/fixture.c" <<'EOF'
#include <efi.h>
#include <efilib.h>
EFI_STATUS efi_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *sys){
    InitializeLib(image,sys);
    Print(L"NativeOS loader fixture ran\r\n");
    return EFI_SUCCESS;
}
EOF
gcc -I"$efi/include/efi" -I"$efi/include/efi/x86_64" -DGNU_EFI_USE_MS_ABI \
    -fshort-wchar -fpic -ffreestanding -fno-stack-protector -mno-red-zone -maccumulate-outgoing-args \
    -c "$t/fixture.c" -o "$t/fixture.o"
ld -nostdlib -znocombreloc -T "$efi/lib/elf_x86_64_efi.lds" -shared -Bsymbolic \
    "$efi/lib/crt0-efi-x86_64.o" "$t/fixture.o" -L"$efi/lib" -lefi -lgnuefi -o "$t/fixture.so"
objcopy --strip-all -j .text -j .sdata -j .data -j .dynamic -j .dynsym -j .rel -j .rela -j .reloc \
    -j .rodata -j .dynstr --output-target=efi-app-x86_64 "$t/fixture.so" "$TEST_LOADER"
python3 -Bu media/check-boot.py "$release" "$@"
