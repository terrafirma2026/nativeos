# Limine selects the PC payload. Pi firmware reads the same FAT partition.
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
iso="$tmp/iso"
mkdir "$iso"
wall=${NATIVE_WALLPAPER:-build/Alpine.bgrx}
if [[ -f "$wall" && $(stat -c %s "$wall") != 8294400 ]]; then
    echo "Expected a 1920x1080 BGRX wallpaper" >&2
    exit 1
fi
cp boot/x86/multiboot/README.md "$iso/README.TXT"
pi4=boards/raspberry-pi-4
mkdir "$iso/pi4"
cp "$pi4"/{README.md,media.sh,pi4.py} "$iso/pi4/"
cp media/README.md "$iso/UEFI-GUIDE.TXT"
cp media/updates.md "$iso/updates.md"
mkdir "$iso/partition"
cp media/partition/README.md "$iso/partition/"
mkdir "$iso/licenses"
cp "$NATIVE_DEBUG_ROOT/packages.txt" "$iso/licenses/alpine-packages.txt"
cp media/debug/{build.sh,modules.sh,deps.sh,init,wifi,xorg.conf} media/partition/stage.sh "$iso/licenses/"
cp drivers/network/wifi/quz/LICENCE.iwlwifi_firmware "$iso/licenses/"
cp network/https/BearSSL-LICENSE.txt "$iso/licenses/BearSSL.txt"
cp network/vendor/*-LICENSE.txt "$iso/licenses/"
cp dev/tiny/vendor/COPYING "$iso/licenses/TinyCC.txt"
# Ship the compiler sources and guest linker scripts with the image.
tar --sort=name --mtime=@0 --owner=0 --group=0 -czf "$iso/TinyCC-source.tar.gz" \
    dev/examples/{http,window,edu,pch,sata,pci}.c dev/tiny/vendor \
    dev/tiny/{include/native.h,include/network.h,include/driver.h,config.h,guest.c,guest.ld,nxlink.h,runtime.h,build.sh,pack.py,unpack.h,README.md}
mkdir -p "$iso/boot/limine" "$iso/EFI/BOOT"
cp "$loader"/limine-{bios.sys,bios-cd.bin} "$iso/boot/limine/"
cp "$loader"/{LICENSE,3RDPARTY.md} "$iso/boot/limine/"
cp "$loader"/BOOT{IA32,X64}.EFI "$iso/EFI/BOOT/"
cp "$out"/native-{ia-32,x86-64}.elf packages/seed/native.cat "$iso/boot/"
conf="$iso/boot/limine/limine.conf"
cp boot/x86/multiboot/limine.conf "$conf"
if [[ -f "$wall" ]]; then
    cp "$wall" "$iso/boot/Alpine.bgrx"
    printf '    module_path: boot():/boot/Alpine.bgrx\n    module_string: wall\n' >> "$conf"
fi
# Both initramfs images receive the same system tree.
system="$tmp/system"
mkdir -p "$system/boot/limine"
cp -r "$iso/EFI" "$system/"
cp "$iso/boot/limine/limine-bios.sys" "$system/boot/limine/"
cp "$iso"/boot/{native-*.elf,native.cat} "$system/boot/"
if [[ -f "$wall" ]]; then cp "$wall" "$system/boot/Alpine.bgrx"; fi
if [[ -n ${NATIVE_QUZ_FIRMWARE:-} ]]; then
    cp "$NATIVE_QUZ_FIRMWARE" "$iso/boot/quz.ucode"
    cp "$NATIVE_QUZ_FIRMWARE" "$system/boot/quz.ucode"
    printf '    module_path: boot():/boot/quz.ucode\n    module_string: quz\n' >> "$conf"
fi
if [[ -n ${NATIVE_UPDATE_MANIFEST:-} ]]; then
    python3 -B media/update.py verify "$out" "$NATIVE_UPDATE_MANIFEST"
    cp "$NATIVE_UPDATE_MANIFEST" "$system/boot/Update.sig"
fi
# One FAT partition serves El Torito, USB UEFI and Pi firmware.
arm="$NATIVE_DEBUG_ROOT/tmp/pi-apks"
rk="$NATIVE_DEBUG_ROOT/tmp/arm-host"
orange=boards/orange-pi-5-plus
ub="${PI_TOOLS:-$HOME/.cache/nativeos/pi-tools}/ubsrc"
[[ -x "$ub/tools/mkimage" && -s "$arm/boot/vmlinuz-rpi" && -s "$rk/boot/vmlinuz-lts" ]] || { echo "Run bash $pi4/prepare.sh first." >&2; exit 1; }
source "$pi4"/bootfs.sh
pi_boot_tree "$tmp/pi-boot" "$out/pi"
"$ub/tools/mkimage" -A arm64 -T script -C none -n NativeOS -d "$orange/boot.cmd" "$out/opi5plus/boot.scr" >/dev/null
bash boot/arm64/host.sh "$arm" "$out/pi" "$tmp/pi-boot" "$rk" "$out/opi5plus"
# Unpack the ARM64 Linux Image in Alpine's EFI zboot container for booti.
python3 - "$rk/boot/vmlinuz-lts" "$out/opi5plus/install.img" <<'PY'
from pathlib import Path
import struct,sys,zlib
src=Path(sys.argv[1]).read_bytes()
start,length=struct.unpack_from("<II",src,8)
Path(sys.argv[2]).write_bytes(zlib.decompress(src[start:start+length],31))
PY
"$ub/tools/mkimage" -A arm64 -T script -C none -n NativeOS -d "$pi4"/menu.cmd "$tmp/native.scr" >/dev/null
cp "$ub/u-boot.bin" "$tmp/menu.bin"
sed 's/^kernel=kernel8.img$/kernel=menu.bin/' "$pi4"/config.txt >"$tmp/config.txt"
mkdir "$iso/licenses/pi4"
cp "$ub/COPYING" "$ub/.config" boot/arm64/host.sh "$pi4"/{prepare.sh,menu.cmd} "$orange/boot.cmd" "$iso/licenses/pi4/"
awk '/^P:/{name=substr($0,3)} /^V:/{print name "-" substr($0,3)}' "$arm/lib/apk/db/installed" >"$iso/licenses/pi4/alpine-packages.txt"
basename "$rk"/lib/modules/*-lts >"$iso/licenses/pi4/arm-kernel.txt"
# Stage after packing the installer, which needs the original Pi configuration.
esp="$tmp/pi-boot"
echo native.workspace=ram >"$esp/cmdline.txt"
cp -r "$iso/EFI" "$esp/"
cp "$tmp"/{menu.bin,native.scr,config.txt} "$out/pi"/host.{img,cpio} "$out/opi5plus/boot.scr" "$esp/"
mkdir "$esp/opi5plus"
cp "$out/opi5plus"/{native.img,install.img} "$orange/README.md" "$esp/opi5plus/"
cp "$rk/boot/dtbs-lts/rockchip/rk3588-orangepi-5-plus.dtb" "$esp/opi5plus/board.dtb"
# Two FATs at 512 bytes per cluster need ~1.6%. Allow 2%, keep 4 MiB
# free and round up to 4 MiB. Stay above the FAT32 cluster minimum.
read -r kib _ < <(du -sk --apparent-size "$esp")
kib=$(( (kib + kib/50 + 4096 + 4095) / 4096 * 4096 ))
if ((kib < 65536)); then kib=65536; fi
mkfs.fat -C --invariant -F32 -s 1 "$iso/esp.img" "$kib" >/dev/null
mcopy -si "$iso/esp.img" "$esp"/* ::/
bash media/debug/build.sh "$iso" "$system" "$loader"
host_entry(){
    cat >>"$conf" <<EOF
/$1
    $2: $3
    protocol: linux
    path: boot():/boot/$3.kernel
    module_path: boot():/boot/$3.img
    module_path: boot():/boot/$3-$4.img
    module_path: boot():/boot/$4.img
    cmdline: quiet console=tty0 console=ttyS0,115200 fbcon=nodefer native_fw=\${FW_TYPE} native_mode=$4
EOF
}
for arch in ia-32 x86-64; do host_entry Debug if_arch "$arch" debug; done
for arch in ia-32 x86-64; do host_entry "Install and maintenance" if_loader_arch "$arch" install; done
xorriso -as mkisofs -quiet -R -J -V NATIVEOS -o "$tmp/NativeOS.iso" \
  -b boot/limine/limine-bios-cd.bin -no-emul-boot -boot-load-size 4 -boot-info-table \
  --efi-boot esp.img -efi-boot-part --efi-boot-image --protective-msdos-label "$iso"
"$loader/limine" bios-install "$tmp/NativeOS.iso"
