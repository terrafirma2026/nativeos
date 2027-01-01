#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
here=boards/orange-pi-5-plus
tools=${PI_TOOLS:-$HOME/.cache/nativeos/pi-tools}
ub=$tools/ubsrc
src=$ub/dts/upstream
out=$(mktemp -d)
trap 'rm -rf -- "$out"' EXIT
gcc -E -nostdinc -I"$src/include" -I"$ub/include" -undef -D__DTS__ -x assembler-with-cpp \
    "$src/src/arm64/rockchip/rk3588-orangepi-5-plus.dts" | dtc -q -I dts -O dtb -o "$out/rk.dtb"
cc -I. -O2 -Wall -Werror -no-pie "$here/tree_test.c" -lfdt -o "$out/tree_test"
"$out/tree_test" "$out/rk.dtb"
bash boot/arm64/build.sh "$here" cortex-a55 "$out/opi5plus" native.img -DARM_VIRT_TEST
python3 -B "$here/check.py" "$out/opi5plus/native.img"
if (($#)); then python3 -B "$here/install_test.py" "$1" "$out/opi5plus/native.img"; fi
