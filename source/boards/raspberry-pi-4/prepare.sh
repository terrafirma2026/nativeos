#!/bin/bash
# Run after the normal x86-64 host setup. Alpine's apk installs the target
# architecture without executing ARM binaries or enabling host binfmt.
set -euo pipefail
tools=${PI_TOOLS:-$HOME/.cache/nativeos/pi-tools}
base=${NATIVE_DEBUG_ROOT:-$HOME/.cache/nativeos/alpine}
dir=/tmp/pi-apks
root=$base$dir
priv=()
if (( EUID )); then priv=(sudo); fi
mkdir -p "$tools"
if [[ ! -d $root/etc/apk ]]; then
    "${priv[@]}" mkdir -p "$root"
    curl -fLSs https://dl-cdn.alpinelinux.org/alpine/v3.23/releases/aarch64/alpine-minirootfs-3.23.8-aarch64.tar.gz |
        "${priv[@]}" tar xz -C "$root" ./etc/{apk/keys,apk/repositories,group,passwd,services,protocols}
fi
"${priv[@]}" chroot "$base" /sbin/apk --root "$dir" --initdb --arch aarch64 --no-scripts add \
    busybox busybox-binsh linux-rpi python3 dosfstools mtools lsblk kmod eudev \
    qemu-system-aarch64 qemu-ui-sdl xorg-server xf86-video-fbdev xf86-input-libinput xkeyboard-config xkbcomp
# A separate root keeps the Rockchip kernel and module tree out of the Pi build.
arm="$base/tmp/arm-host"
if [[ ! -d $arm/etc/apk ]]; then
    "${priv[@]}" mkdir -p "$arm/etc"
    "${priv[@]}" cp -a "$root/etc/apk" "$arm/etc/"
fi
"${priv[@]}" chroot "$base" /sbin/apk --root /tmp/arm-host --initdb --arch aarch64 --no-scripts add linux-lts
ub="$tools/ubsrc"
if [[ ! -f "$ub/Makefile" ]]; then
    mkdir -p "$ub"
    curl -fLSs https://codeload.github.com/u-boot/u-boot/tar.gz/refs/tags/v2025.10 |
        tar xz -C "$ub" --strip-components 1
fi
export CROSS_COMPILE=${CROSS_COMPILE:-aarch64-linux-gnu-}
if ! command -v "${CROSS_COMPILE}gcc" >/dev/null; then
    # Ubuntu's full cross compiler package conflicts with gcc-multilib.
    # Keep the ARM compiler in the build cache alongside the host tools.
    mkdir -p "$tools/cross"
    cd "$tools/cross"
    version=$(gcc -dumpversion)
    apt-get download "gcc-$version-aarch64-linux-gnu" "cpp-$version-aarch64-linux-gnu" \
        "libgcc-$version-dev-arm64-cross" binutils-aarch64-linux-gnu
    for deb in *.deb; do dpkg-deb -x "$deb" .; done
    ln -sf "aarch64-linux-gnu-gcc-$version" usr/bin/aarch64-linux-gnu-gcc
    export PATH="$PWD/usr/bin:$PATH"
    export LD_LIBRARY_PATH="$PWD/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi
cd "$ub"
make rpi_arm64_defconfig
scripts/config --enable CMD_BOOTMENU --enable USE_BOOTCOMMAND --set-val BOOTDELAY -2 \
    --disable ENV_IS_IN_FAT --enable ENV_IS_NOWHERE --disable TOOLS_MKEFICAPSULE \
    --set-str BOOTCOMMAND 'for bus in mmc usb; do for unit in 0 1 2 3 4 5 6 7; do if fatload ${bus} ${unit}:2 0x06000000 native.scr; then source 0x06000000; fi; done; done'
make olddefconfig
make -j"${JOBS:-4}"
