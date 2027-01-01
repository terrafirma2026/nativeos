#!/bin/bash
# Both ABIs use one host builder. Load only the selected mode's tools.
set -euo pipefail
here=$(realpath "$(dirname "$0")")
iso=$(realpath "$1")
system=$(realpath "$2")
loader=$(realpath "$3")
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
pack(){
    (cd "$1" && find . -print0 | sort -z | cpio --quiet -o -0 -H newc --owner 0:0) |
        zstd -q -T4 -15 -o "$iso/boot/$2.img"
}
base=$(realpath "${NATIVE_DEBUG32_ROOT:-$HOME/.cache/nativeos/alpine-x86}")
for root in "$base" "$NATIVE_DEBUG_ROOT"; do
    [[ -x "$root/usr/libexec/Xorg" ]] || { echo "Refresh $root with media/debug/deps.sh" >&2; exit 1; }
done
enter=(chroot "$base")
if ((EUID)); then enter=(sudo "${enter[@]}"); fi
"${enter[@]}" /sbin/apk info -v > "$iso/licenses/alpine-x86-packages.txt"
(
out="$tmp/ia-32"
mkdir -p "$out"
tmp=$(mktemp -d "$base/tmp/native-install.XXXXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
mkdir -p "$tmp/install"/{sbin,install}
mkdir -p "$tmp/src"/{boot,filesystem,media/partition}
cp -r boot/disk "$tmp/src/boot/"
cp filesystem/*.h "$tmp/src/filesystem/"
cp -r display "$tmp/src/"
cp "$here"/../partition/{plan,display}.c "$tmp/src/media/partition/"
cp "$loader"/{limine.c,limine-bios-hdd.h} "$tmp/"
"${enter[@]}" /bin/sh -ec '
    cd "$1"
    gcc -D_FILE_OFFSET_BITS=64 -Os -o install/sbin/limine limine.c
    gcc -D_FILE_OFFSET_BITS=64 -Os -shared -fPIC -Wall -Werror -o install/install/plan.so src/media/partition/*.c
' sh "${tmp#"$base"}"
cp -r "$tmp/install" "$out/"
)
mkdir -p "$tmp/x86-64/install/install"
gcc -shared -nostdlib -fPIC -Os -Wall -Werror -o "$tmp/x86-64/install/install/plan.so" "$here"/../partition/{plan,display}.c

build_host(){
    local arch=$1 base=$2 qemu=$3 fs="$tmp/$1/root" install="$tmp/$1/install" debug="$tmp/$1/debug"
    mkdir -p "$fs"/{dev,proc,sys,run,tmp,root,var,etc,usr/lib,mnt} "$debug"
    chmod 1777 "$fs/tmp"
    cd "$base"
    cp -a --parents bin sbin etc/{group,passwd,protocols,services} lib/{ld-musl-*,libc.*} usr/lib/udev "$fs/"
    find usr/bin -type l -lname '*busybox' -exec cp -a --parents -t "$fs/" {} +
    install -m755 "$here/init" "$fs/init"
    rsync -a --exclude='libLLVM*' --exclude='libgallium*' --exclude='libSPIRV*' \
        --exclude='libisl*' --exclude='libbfd*' --exclude='libmpfr*' \
        --include='lib*.so*' --exclude='*' usr/lib/ "$fs/usr/lib/"
    local k
    k=$(basename lib/modules/*)
    mods=(simpledrm nvme ahci sd_mod usb_storage uas vfat nls_cp437 nls_utf8 efivarfs af_packet ccm cmac ctr kvm_intel kvm_amd evdev atkbd psmouse usbhid hid_generic hid_multitouch hid_apple xhci_pci ehci_pci uhci_hcd
          virtio_pci virtio_net e1000 e1000e igb r8169 realtek cdc_ether r8152 iwlwifi iwlmvm
          snd_hda_intel snd_hda_codec_generic snd_usb_audio)
    if [[ $arch == x86-64 ]]; then mods+=(hid_logitech_hidpp igc); fi
    for f in lib/modules/"$k"/kernel/sound/hda/codecs/realtek/*.ko.*; do
        mods+=("$(basename "${f%%.ko.*}")")
    done
    source "$here/modules.sh"
    cp boot/vmlinuz-lts "$iso/boot/$arch.kernel"
    pack "$fs" "$arch"
    cp -a --parents usr/bin/{openssl,ntfsfix,ntfsls,sgdisk,python3*} usr/sbin/{ntfsresize,resize2fs,dumpe2fs} "$install/"
    rsync -aR --exclude='__pycache__' --exclude='idlelib' --exclude='tkinter' --exclude='ensurepip' usr/lib/python3.*/ "$install/"
    pack "$install" "$arch-install"
    cp -a --parents usr/libexec/Xorg usr/bin/{xkbcomp,openvt,qemu-system-"$qemu"} usr/lib/{qemu,xorg} "$debug/"
    pack "$debug" "$arch-debug"
}
(build_host ia-32 "$base" i386)
base=$(realpath "$NATIVE_DEBUG_ROOT")
(build_host x86-64 "$base" x86_64)

fs="$tmp/install"
source "$here/../partition/stage.sh"
pack "$fs" install
fs="$tmp/debug"
mkdir -p "$fs/etc/X11"
install -Dm755 "$here/wifi" "$fs/bin/debug-wifi"
cp "$here/xorg.conf" "$fs/etc/X11/"
cd "$base"
cp -a --parents lib/firmware/rtl_nic usr/share/{alsa,udhcpc,X11,libinput} \
    usr/share/qemu/{bios-256k.bin,vgabios-stdvga.bin,kvmvapic.bin,linuxboot_dma.bin} "$fs/"
cp -L --parents lib/firmware/iwlwifi-{8265-36,QuZ-a0-jf-b0-77,QuZ-a0-hr-b0-77}.ucode.zst "$fs/"
# One read-only Limine CD for both QEMU targets. No nested installer or host.
guest="$tmp/guest/boot"
mkdir -p "$guest/limine"
cp "$loader"/limine-{bios.sys,bios-cd.bin} "$guest/limine/"
cp "$system"/boot/{native-*.elf,native.cat} "$guest/"
for file in Alpine.bgrx quz.ucode; do
    if [[ -f "$system/boot/$file" ]]; then cp "$system/boot/$file" "$guest/"; fi
done
sed 's/^timeout:.*/timeout: 0/; /protocol: multiboot2/a\    cmdline: hosted
' "$iso/boot/limine/limine.conf" > "$guest/limine/limine.conf"
xorriso -as mkisofs -quiet -R -J -V NATIVEGUEST -o "$fs/guest.iso" \
    -b boot/limine/limine-bios-cd.bin -no-emul-boot -boot-load-size 4 -boot-info-table "$tmp/guest"
pack "$fs" debug
