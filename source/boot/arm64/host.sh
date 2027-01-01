#!/bin/bash
# Both ARM boards boot one initramfs. Only the host kernels and boot files differ.
set -euo pipefail
base=$(realpath "$1")
out=$(realpath "$2")
fs=$(mktemp -d)
trap 'rm -rf -- "$fs"' EXIT
mkdir -p "$fs"/{proc,sys,dev,run,tmp,root,mnt,var,usr/sbin,install,system,etc/X11}
chmod 1777 "$fs/tmp"
install -m755 media/debug/init "$fs/init"
cp media/debug/xorg.conf "$fs/etc/X11/"
cp media/partition/{install,resize,release,pi}.py "$fs/install/"
cp -r "$3" "$fs/system/boot"
cp "$fs/system/boot/bcm2711-rpi-4-b.dtb" "$fs/system/guest.dtb"
fdtput -t s "$fs/system/guest.dtb" /aliases mmc0 /soc/mmc@7e300000
fdtput -t s "$fs/system/guest.dtb" /soc/usb@7e980000 status okay
cp "$base/boot/vmlinuz-rpi" "$out/host.img"
(
    cd "$base"
    cp -a --parents bin sbin etc/{passwd,group,protocols,services} lib/{ld-musl-*,libc.*} \
        usr/{bin,libexec,lib/udev,lib/xorg,lib/qemu,share/X11,share/libinput} "$fs/"
    rsync -a --exclude='libLLVM*' --exclude='libgallium*' --exclude='libSPIRV*' \
        --include='lib*.so*' --exclude='*' usr/lib/ "$fs/usr/lib/"
    rsync -a --exclude='__pycache__' --exclude='test' usr/lib/python3.* "$fs/usr/lib/"
)
# Reuse the installer, device discovery, Python and utilities. Collect only
# the Rockchip kernel modules needed for the console and storage.
(
    tmp=$(mktemp -d)
    trap 'rm -rf -- "$tmp"' EXIT
    modules=$PWD/media/debug/modules.sh
    base=$(realpath "$4")
    cd "$base"
    k=$(basename lib/modules/*-lts)
    mods=(nvme mmc_block dw_mmc_rockchip sdhci_pci sdhci_of_dwcmshc phy_rockchip_snps_pcie3 evdev usbhid hid_generic hid_logitech_dj hid_logitech_hidpp
          xhci_pci xhci_plat_hcd usb_storage uas sd_mod dwc3 dwc3_of_simple dwc3_generic_plat
          ohci_platform ehci_platform phy_rockchip_inno_usb2 phy_rockchip_usbdp
          phy_rockchip_naneng_combphy phy_rockchip_samsung_hdptx spi_rockchip rk8xx_spi
          pinctrl_rk805 clk_rk808 rk808_regulator gpio_regulator fixed i2c_rk3x
          simpledrm rockchipdrm dw_hdmi_qp pwm_rockchip)
    source "$modules"
)
mkdir -p "$fs/system/orange/opi5plus"
cp "$5/boot.scr" "$fs/system/orange/"
cp "$5/native.img" "$fs/system/orange/opi5plus/"
(cd "$fs" && find . -print0 | sort -z | cpio --quiet -o -0 -H newc --owner 0:0) |
    zstd -q -T4 -8 -f -o "$out/host.cpio"
