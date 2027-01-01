#!/bin/bash
# Populate a private Alpine build root. No host packages or mounts are changed.
set -euo pipefail
dest=${1:?Supply an empty directory on a Linux filesystem}
mkdir -p "$dest"
[[ -z $(ls -A "$dest") ]] || { echo "Expected an empty directory" >&2; exit 1; }
cd "$dest"
arch=${2:-x86_64}
case "$arch" in
    x86_64) extra=(qemu-system-x86_64 linux-firmware-rtl_nic linux-firmware-intel) ;;
    x86)    extra=(qemu-system-i386 gcc musl-dev linux-headers) ;;
    *) echo "Expected x86 or x86_64" >&2; exit 2 ;;
esac
curl -fLSs "https://dl-cdn.alpinelinux.org/alpine/v3.23/releases/$arch/alpine-minirootfs-3.23.8-$arch.tar.gz" -o base.tgz
if [[ $arch == x86_64 ]]; then
    echo '56e2810205c17a5dff78cdd7b2c2af4ccdef16f18d765d5bb0f527438b136676  base.tgz' | sha256sum -c
fi
tar xf base.tgz
cp /etc/resolv.conf etc/
chroot . /sbin/apk add --no-scripts --no-progress python3 ntfs-3g-progs e2fsprogs-extra lsblk blkid sfdisk sgdisk dosfstools openssl \
    linux-lts kmod eudev \
    qemu-ui-sdl qemu-audio-alsa xorg-server xf86-video-fbdev \
    xf86-input-libinput xkbcomp xkeyboard-config wpa_supplicant "${extra[@]}"
chroot . /sbin/apk list --installed > packages.txt
