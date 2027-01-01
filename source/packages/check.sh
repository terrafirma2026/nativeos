#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
bash apps/build.sh "$tmp"
bash network/https/build.sh "$tmp" --store
python3 -B packages/test_catalog.py "$tmp"
bash version.sh "$tmp"
bash network/build.sh "$tmp"
tar -C "$tmp" -xf network/vendor/libsodium-1.0.22.tar.xz include
gcc -I"$tmp/include/sodium" -std=c11 -O2 -Wall -Wextra -Werror -Wl,--gc-sections tests/console/catalogue.c "$tmp/libnetwork.a" -o "$tmp/catalogue"
"$tmp/catalogue"
gcc -I. -I"$tmp" -std=c11 -DNATIVE_STORE_TEST -Wall -Wextra -Werror -Wno-unused-function \
    -fsanitize=address,undefined -fno-omit-frame-pointer -ffunction-sections -fdata-sections \
    -O2 -no-pie -Wl,--gc-sections tests/network/store.c "$tmp/libnetwork.a" \
    "$tmp/digest.o" "$tmp/libbearssl.a" -o "$tmp/store"
(cd "$tmp" && ./store)
