#!/bin/bash
# Freestanding C for both the hosted test fixture and Native x86-64.
set -euo pipefail
out=$(realpath "$1")
dir=$(cd "$(dirname "$0")";pwd)
console="$dir/../services/console"
source "$dir/units.sh"
t=$(mktemp -d)
trap 'rm -rf -- "$t"' EXIT
cd "$t"
tar xf "$dir/vendor/libsodium-1.0.22.tar.xz"
tar xf "$dir/vendor/lwip-2.2.1.tar.xz"
flags=(-std=gnu11 -Os -U_FORTIFY_SOURCE -ffreestanding -fpic -mno-red-zone -fno-stack-protector
       -fno-asynchronous-unwind-tables -ffunction-sections -fdata-sections -Iinclude/sodium -Iinclude -I"$dir" -I"$console" -I"$out")
gcc "${flags[@]}" -DCONFIGURED=1 -DHAVE_TI_MODE=1 -DNATIVE_LITTLE_ENDIAN=1 -DSODIUM_STATIC=1 -c "${sodium[@]}"
gcc "${flags[@]}" -c "${lwip[@]}"
shift
gcc "${flags[@]}" "$@" -Wall -Wextra -Werror -c "$console"/{commands,files,store}.c "$dir/transport.c"
ar cr libnetwork.a *.o
cp libnetwork.a "$out/"
