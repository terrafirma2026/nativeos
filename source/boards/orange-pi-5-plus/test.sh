#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
here=boards/orange-pi-5-plus
tools=$(realpath "${PI_TOOLS:-$HOME/.cache/nativeos/pi-tools}")
ub=$tools/ubsrc
src=$ub/dts/upstream
out=$(mktemp -d)
trap 'rm -rf -- "$out"' EXIT
gcc -E -nostdinc -I"$src/include" -I"$ub/include" -undef -D__DTS__ -x assembler-with-cpp \
    "$src/src/arm64/rockchip/rk3588-orangepi-5-plus.dts" | dtc -q -I dts -O dtb -o "$out/rk.dtb"
cc -I. -O2 -Wall -Werror -no-pie "$here/tree_test.c" -lfdt -o "$out/tree_test"
cc -I. -O2 -Wall -Werror -no-pie tests/network/rtl8125_test.c -o "$out/rtl8125_test"
"$out/rtl8125_test"
cc -I. -O2 -Wall -Werror -no-pie tests/storage/dw_mmc_test.c -o "$out/dw_mmc_test"
"$out/dw_mmc_test"
trees=("$out/rk.dtb")
if (($#)); then
    python3 -B - "$1" "$out/iso.dtb" <<'PY'
from pathlib import Path
import struct, subprocess, sys
image=Path(sys.argv[1]).resolve()
with image.open("rb") as f:
    part=struct.unpack_from("<I",f.read(512),470)[0]
subprocess.run(["mcopy","-i",str(image)+"@@"+str(part*512),"::/opi5plus/board.dtb",sys.argv[2]],check=True)
PY
    trees+=("$out/iso.dtb")
fi
"$out/tree_test" "${trees[@]}"
cc -I. -O2 -Wall -Werror -Wno-unused-function -no-pie tests/gpu/arm_layout_test.c -o "$out/arm_layout_test"
"$out/arm_layout_test"
for size in SMALL 4K; do
    cc -I. -O2 -Wall -Werror -Wno-unused-function -no-pie -D"RGA_TEST_$size" tests/gpu/rga2_test.c -lfdt -o "$out/rga2_test"
    "$out/rga2_test" "${trees[@]}"
done
cc -I. -O2 -Wall -Werror tests/usb/dwc3_test.c drivers/usb/device/registry.c -o "$out/dwc3_test"
"$out/dwc3_test"
bash tests/usb/dwc3.sh
bash boot/arm64/build.sh "$here" cortex-a55 "$out/opi5plus" native.img -DARM_VIRT_TEST
python3 -B "$here/check.py" "$out/opi5plus/native.img"
python3 -B "$here/check.py" "$out/opi5plus/native.img" --ohci
python3 -B "$here/check.py" "$out/opi5plus/native.img" --mixed
python3 -B "$here/check.py" "$out/opi5plus/native.img" --hubs
python3 -B "$here/check.py" "$out/opi5plus/native.img" --fanout
python3 -B "$here/ehci_test.py" "$out/opi5plus/native.img"
bash tests/dma/pl330.sh
cc -I. -O2 -DTEST_I2S tests/audio/sound_store_test.c -o "$out/board_audio"
"$out/board_audio"
if (($#)); then
    python3 -B "$here/install_test.py" "$1" "$out/opi5plus/native.img"
    python3 -B "$here/install_test.py" "$1" "$out/opi5plus/native.img" --emmc
    python3 -B "$here/install_test.py" "$1" "$out/opi5plus/native.img" --sd
    python3 -B "$here/install_test.py" "$1" "$out/opi5plus/native.img" --nvme
    # A separate virt firmware lets U-Boot discover the emulated SSD, eMMC or microSD,
    # execute its installed boot.scr and pass the workspace tag to Native.
    cp -a "$ub" "$out/uboot"
    (
        cd "$out/uboot"
        export CROSS_COMPILE=${CROSS_COMPILE:-aarch64-linux-gnu-}
        export PATH="$tools/cross/usr/bin:$PATH"
        export LD_LIBRARY_PATH="$tools/cross/usr/lib/x86_64-linux-gnu:${LD_LIBRARY_PATH:-}"
        make -s mrproper
        make -s qemu_arm64_defconfig
        scripts/config --enable MMC --enable DM_MMC --enable MMC_SDHCI --enable MMC_PCI --enable CMD_MMC \
            --enable CMD_NVME --enable CMD_SOURCE --enable CMD_BOOTI --enable CMD_IMPORTENV \
            --enable CMD_FAT --disable TOOLS_MKEFICAPSULE --disable ENV_IS_IN_FLASH --enable ENV_IS_NOWHERE \
            --set-val BOOTDELAY -2 --enable USE_BOOTCOMMAND --set-str BOOTCOMMAND \
            'pci enum;mmc list;if mmc dev 0; then setenv devtype mmc; else nvme scan;setenv devtype nvme; fi;setenv fdtfile rockchip/rk3588-orangepi-5-plus.dtb;setenv devnum 0;setenv distro_bootpart 1;setenv kernel_addr_r 0x40080000;fatload ${devtype} 0:1 0x48000000 boot.scr;source 0x48000000'
        make -s olddefconfig
        make -s -j"${JOBS:-4}"
    )
    export NATIVE_ARM_VIRT_UBOOT="$out/uboot/u-boot.bin"
    python3 -B "$here/install_test.py" "$1" "$out/opi5plus/native.img" --nvme --all
    python3 -B "$here/install_test.py" "$1" "$out/opi5plus/native.img" --emmc --all
    python3 -B "$here/install_test.py" "$1" "$out/opi5plus/native.img" --sd --all
fi
