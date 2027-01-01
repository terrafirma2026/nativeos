# Assemble the Pi boot files once. Each destination supplies its own cmdline.txt.
pi_boot_tree() (
    set -euo pipefail
    local boot=$1 out=$2 dtc fw
    fw=${PI_FIRMWARE:-$HOME/.cache/nativeos/pi4-fw-5ae53961}
    mkdir "$boot" "$boot/overlays"
    cp "$fw"/{bcm2711-rpi-4-b.dtb,start4.elf,fixup4.dat,LICENCE.broadcom} "$boot/"
    cp "$fw"/overlays/{disable-bt,dwc2}.dtbo "$boot/overlays/"
    cp boards/raspberry-pi-4/config.txt "$out/kernel8.img" "$boot/"
    dtc=${DTC_DIR:-$HOME/.cache/nativeos/pi-tools/dtc-1.7.2}
    {
        echo "libfdt 1.7.2 (BSD-2-Clause)"
        grep -h 'Copyright' "$dtc"/libfdt/{fdt.c,fdt_ro.c,fdt_addresses.c,*.h} | sort -u
        sed -n '/^Redistribution and use/,$p' "$dtc/BSD-2-Clause"
        sed -n '1,19p' filesystem/fatfs/ff.c
        cat network/vendor/*-LICENSE.txt
    } > "$boot/NOTICE.TXT"
    cp boards/raspberry-pi-4/README.md "$boot/NATIVE.TXT"
)
