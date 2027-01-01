#!/bin/bash
# The Pi host shares the installer console and Debug launcher with both PC hosts.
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
(cd "$fs" && find . -print0 | sort -z | cpio --quiet -o -0 -H newc --owner 0:0) |
    zstd -q -T4 -8 -f -o "$out/host.cpio"
