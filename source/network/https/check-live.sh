#!/bin/bash
# Opt-in. The only endpoint is the public NativeOS catalogue.
set -euo pipefail
cd "$(dirname "$0")/../.."
d=${BUILD_DIR:-build}
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
gcc -O2 -I. -Wall -Wextra -Werror tests/network/tls_lifetime.c "$d/https.o" "$d/libbearssl.a" -o "$tmp/lifetime"
"$tmp/lifetime"
gcc -O2 -Wl,--gc-sections -I. -I"$d" -Wno-deprecated-declarations tests/network/web_live.c boot/x86/stack.S \
    filesystem/workspace.c filesystem/fatfs/ff.c "$d/drivers64/nt.o" \
    "$d/libnetwork.a" "$d/https.o" "$d/libbearssl.a" \
    $(pkg-config --cflags --libs slirp) -o "$tmp/web"
timeout 30 "$tmp/web" > "$tmp/native.cat"
python3 -B packages/catalog.py verify "$tmp/native.cat" --minimum 3
cmp "$tmp/native.cat" ../docs/catalog/native.cat
echo "PASS live DNS, TCP, TLS and signed Pages catalogue match"
