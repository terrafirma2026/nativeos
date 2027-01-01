#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
bash dev/tiny/build.sh "$tmp"
cc=${CC:-gcc}
for test in unpack component; do
    "$cc" -I. -I"$tmp" -std=c11 -O2 -Wall -Wextra -Werror -no-pie \
        -fsanitize=address,undefined -fno-sanitize-recover=all "dev/tiny/${test}_test.c" -o "$tmp/$test"
    "$tmp/$test" "$tmp/tinycc.pkg"
done
"$cc" -I"$tmp" -std=c11 -O2 -Wall -Wextra -Werror -no-pie \
    -fsanitize=address,undefined -fno-sanitize-recover=all dev/tiny/test.c -o "$tmp/test"
"$tmp/test"
"$cc" -I"$tmp" -std=c11 -O2 -Wall -Wextra -Werror -fPIE -pie \
    -fsanitize=undefined -fno-sanitize-recover=all dev/tiny/cross_test.c -o "$tmp/cross"
"$tmp/cross"
bash version.sh "$tmp"
bash apps/build.sh "$tmp"
for test in native_c document sandbox elapsed; do
    "$cc" -I. -I"$tmp" -DNATIVE_TINYCC=1 -O2 -no-pie -fsanitize=address,undefined \
        -fno-sanitize-recover=all "tests/ui/${test}_test.c" -o "$tmp/notepad"
    "$tmp/notepad"
done
