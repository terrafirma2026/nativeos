#!/bin/bash
# Host checks for the app and driver contracts. No EFI image is produced.
set -euo pipefail
export LC_ALL=C
cd "$(dirname "$0")"
out=$(mktemp -d)
trap 'rm -f -- "$out"/{app,driver,elapsed.o,elapsed1.o,elapsed2.o,elapsed_pins.h,parity,version.h,undefined,view,body}; rmdir -- "$out"' EXIT
cc=${CC:-gcc}
common=(-std=c11 -I.. -Wall -Wextra -Werror -O2)
test_flags=(-fsanitize=undefined,address -fno-omit-frame-pointer -no-pie)
"$cc" "${common[@]}" -ffreestanding -fpic -mno-red-zone -fno-stack-protector \
    -fno-asynchronous-unwind-tables -fno-unwind-tables -c elapsed.c -o "$out/elapsed.o"
"$cc" --version | sed -n '1p'
obj="$out/elapsed.o"
nm -u "$obj" > "$out/undefined"
test ! -s "$out/undefined"
readelf -h "$obj" | grep 'Type:.*REL '
readelf -rW "$obj" | grep 'There are no relocations'
exports=$(nm -g --defined-only --format=posix "$obj" | awk '{print $1, $2}' | sort)
[[ $exports == $'native_app_info R\nnative_app_step T' ]]
printf 'Object file, %s bytes\n' "$(stat -c %s "$obj")"
"$cc" "${common[@]}" "${test_flags[@]}" app_test.c elapsed.c -o "$out/app"
"$out/app"
"$cc" "${common[@]}" "${test_flags[@]}" driver_test.c -o "$out/driver"
"$out/driver"
# Link the actual freestanding object through a standard host linker, too.
"$cc" "${common[@]}" "${test_flags[@]}" app_test.c "$out/elapsed.o" -o "$out/app"
"$out/app"
if [[ ${1:-} == --parity || ${1:-} == --desktop || ${1:-} == --suite ]]; then
    inc=${EFI_PREFIX:-/usr}/include/efi
    (cd .. && bash version.sh "$out" && bash apps/build.sh "$out")
    ui_flags=(-I.. -I"$out" -I"$inc" -I"$inc/x86_64" -DGNU_EFI_USE_MS_ABI
        -O2 -fshort-wchar -ffunction-sections -fdata-sections -Wl,--gc-sections)
    # The full suite already exercises the production registry in tests/audio.
    if [[ $1 != --suite ]]; then
        gcc "${ui_flags[@]}" -flto "${test_flags[@]}" ../tests/audio/hda_registry_test.c -o "$out/parity"
        "$out/parity"
    fi
fi
if [[ ${1:-} == --desktop || ${1:-} == --suite ]]; then
    # The full host suite already runs the built-in window tests.
    if [[ $1 == --desktop ]]; then
        gcc "${ui_flags[@]}" "${test_flags[@]}" ../tests/ui/body_test.c -o "$out/body"
        "$out/body"
    fi
    gcc "${ui_flags[@]}" "${test_flags[@]}" view_test.c "$obj" -o "$out/view"
    "$out/view"
fi
