#!/bin/bash
# Freestanding C shared by hosted tests, x86-64 and ARM64.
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
shift
cc=gcc
units=("$console"/{commands,store}.c)
if [[ "${1:-}" == --arm64 ]]; then
    shift
    board=$1; shift
    cc=clang
    flags+=(-I"$dir/.." "$@")
    set --
    # Keep command parsing compact without changing the transport or crypto flags.
    units=(-Oz)
    if [[ -f "$board/commands.c" ]]; then units+=("$board/commands.c"); fi
fi
"$cc" "${flags[@]}" -DCONFIGURED=1 -DHAVE_TI_MODE=1 -DNATIVE_LITTLE_ENDIAN=1 -DSODIUM_STATIC=1 -c "${sodium[@]}"
"$cc" "${flags[@]}" -c "${lwip[@]}"
flags+=("$@" -Wall -Wextra -Werror)
"$cc" "${flags[@]}" -c "${units[@]}" "$console/files.c"
"$cc" "${flags[@]}" -c "$dir/transport.c"
ar cr libnetwork.a *.o
cp libnetwork.a "$out/"
