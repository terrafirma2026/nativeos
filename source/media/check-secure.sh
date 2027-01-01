#!/bin/bash
# Only disposable virtual firmware and virtual drives. No key survives the test.
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
t=$(mktemp -d)
trap 'rm -rf -- "$t"' EXIT
out=${BUILD_DIR:-build}
efi=${EFI_PREFIX:-/usr}
release="$out/NativeOS.iso"
export OVMF_CODE="${OVMF_SECURE_CODE:-$efi/share/OVMF/OVMF_CODE_4M.secboot.fd}"
unset NATIVE_SB_KEY NATIVE_SB_CERT NATIVE_UPDATE_MANIFEST
openssl req -newkey rsa:2048 -x509 -sha256 -nodes -days 1 -subj '/CN=NativeOS disposable VM/' \
    -keyout "$t/key" -out "$t/cert" 2>"$t/openssl.log"
virt-fw-vars --input "${OVMF_VARS:-$efi/share/OVMF/OVMF_VARS_4M.fd}" --output "$t/vars.fd" \
    --enroll-cert "$t/cert" --no-microsoft --add-db 64503e50-d06b-4819-b578-91d2a102c30e "$t/cert" --secure-boot
export NATIVE_TEST_SECURE=1 OVMF_VARS="$t/vars.fd"
python3 -Bu media/check-boot.py "$release" "$@"
