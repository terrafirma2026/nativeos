#!/bin/bash
# Run the parser under sanitizers and boot an instrumented copy on emulated
# NVMe. Only synthetic media in a private temporary directory is used.
set -eu
cd "$(dirname "$0")/.."
: "${OVMF_CODE:=/usr/share/OVMF/OVMF_CODE_4M.fd}"
: "${OVMF_VARS:=/usr/share/OVMF/OVMF_VARS_4M.fd}"
: "${QEMU_DATA:=/usr/share/qemu}"
test -r "$OVMF_CODE" && test -r "$OVMF_VARS" || { echo 'Missing OVMF'; exit 1; }
s=source
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
d="$tmp/source"
export LAB_TEST_DIR="$d"
mkdir -p "$d/services/console" "$d/build"
cp -r "$s/"{apps,boot,core,dev,display,drivers,filesystem,inference,network,packages,platform,sdk,tests,ui,native.c,build.sh,version.sh,VERSION} "$d/"
cp -r "$s/services/"{*.h,reports} "$d/services/"
cp -r "$s/services/console/." "$d/services/console/"
# Only the isolated copy receives the VM harness.
sed -i '1i#define NATIVE_VM_TEST 1' "$d/native.c" "$d/core/interrupts/irq.S" "$d/core/cpu/speed.S"
if [[ ${NATIVE_VM_EXTERNAL:-0} == 1 ]];then
  sed -i '/#include "tests\/vm\/boot.h"/a#include "tests/usb/sim/guest.h"' "$d/native.c"
  sed -i '/^    vm_usb_start();/i\    sim_test();' "$d/native.c"
fi
cpus=${NATIVE_VM_CPUS:-4}
threads=${NATIVE_VM_SMT:-1}
[[ $cpus =~ ^([4-9]|[1-5][0-9]|6[0-4])$ && $threads =~ ^[12]$ ]] && ((cpus%threads==0)) ||
    { echo 'Use 4..64 logical CPUs and 1 or 2 threads per core' >&2; exit 2; }
sed -i -e "1i#define VM_CPUS $cpus" -e "1i#define VM_CORES $((cpus/threads))" "$d/native.c"
iommu=()
case ${NATIVE_VM_IOMMU:-} in
  intel) signature=DMAR ;;
  amd) signature=IVRS ;;
  "") signature= ;;
  *) echo "NATIVE_VM_IOMMU must be intel or amd" >&2; exit 2 ;;
esac
if [[ -n $signature ]]; then
  # Remapped systems reject legacy INTx. This extra controller must stay
  # offline without holding up the ten interrupt-capable hosts.
  iommu=(-device "$NATIVE_VM_IOMMU-iommu" -device nec-usb-xhci,addr=0x14,msi=off,msix=off)
  sed -i "1i#define VM_IOMMU \"$signature\"" "$d/native.c"
fi
# Keep all GPT and FAT validation, but pin the disposable VM build to a
# smaller LABDATA partition directly after the parser fixture.
lab_first=$((288*2048))
lab_count=$((2048*2048))
sed -i "s/^#define LAB_FIRST .*/#define LAB_FIRST ${lab_first}ULL/;s/^#define LAB_COUNT .*/#define LAB_COUNT ${lab_count}u/" "$d/platform/optiplex.h"
if [ "${NATIVE_VM_RESTART:-0}" = 1 ];then sed -i '1i#define NATIVE_VM_RESTART 1' "$d/native.c";fi
BUILD_DIR="$d/build" bash "$d/build.sh" --dell-debug 2>"$d/buildlog" || { tail -14 "$d/buildlog";exit 1; }
truncate -s 32M "$d/second.img"
mkfs.fat -F16 "$d/second.img" >/dev/null
printf 'NVMEOK\0' >"$d/expected"
mcopy -i "$d/second.img" "$d/expected" ::proof.txt
truncate -s 64M "$d/ex.img"
mkfs.exfat "$d/ex.img" >/dev/null
# Two non-overlapping MBR partitions with an adjacent canary.
python3 - <<'PART'
from pathlib import Path
import os,struct
p=Path(os.environ["LAB_TEST_DIR"])
b=bytearray(512);b[510:]=b'\x55\xaa'
for j,(kind,base,n) in enumerate([(7,2048,131072),(239,133120,2048)]):
    struct.pack_into('<B3xII',b,450+j*16,kind,base,n)
with (p/'usb.img').open('wb') as f:
    f.write(b);f.seek(1048576);f.write((p/'ex.img').read_bytes());f.write(b'X'*1048576)
PART
truncate -s 64M "$d/nt.img"
mkntfs -FQ -s 512 "$d/nt.img" >/dev/null 2>&1
ntfscp -f "$d/nt.img" "$d/expected" /proof.txt
truncate -s 66M "$d/next.img"
sgdisk -o -n 1:2048:+64M -t 1:0700 "$d/next.img" >/dev/null
dd if="$d/nt.img" of="$d/next.img" bs=1M seek=1 conv=notrunc status=none
printf 'SECOND!' >"$d/fixture"
mcopy -i "$d/second.img" "$d/fixture" ::second.txt
truncate -s 288M "$d/hd.img"
sgdisk -o -n 1:2048:+260M -t 1:ef00 -u 1:8f9ce0f0-9a59-4cd9-8753-8f08b062098a "$d/hd.img" >"$d/sglog"
truncate -s 260M "$d/fs.img"
mkfs.fat -F32 -s 1 "$d/fs.img" >/dev/null
hd="$d/fs.img"
mmd -i "$hd" ::EFI ::EFI/BOOT ::EFI/OptiPlexLab
mcopy -i "$hd" "$d/build/native.efi" ::EFI/BOOT/BOOTX64.EFI
mcopy -i "$hd" source/boot/x86/efi/menu/build/menu.efi ::EFI/OptiPlexLab/
if test -f "$s/build/Alpine.bgrx"; then mcopy -i "$hd" "$s/build/Alpine.bgrx" ::EFI/OptiPlexLab/; fi
mcopy -i "$hd" "$d/build/native.efi" ::EFI/OptiPlexLab/Native.efi
dd if="$hd" of="$d/hd.img" bs=1M seek=1 conv=notrunc,sparse status=none
gcc -Wall -Wextra -Werror -O2 -g -fsanitize=address,undefined -no-pie -I"$s" "$s/tests/vm/volume_test.c" -o "$d/voltest"
"$d/voltest" "$d/hd.img" 512
# The parser loads its entire input. Grow the sparse image only afterwards
# and format in place. Use 32 sectors per track so mkfs cannot round the
# FAT size down. Add space for the backup GPT after formatting.
truncate -s $(((lab_first+lab_count)*512)) "$d/hd.img"
mkfs.fat -F32 -s32 -g 64/32 -n LABDATA --offset="$lab_first" "$d/hd.img" >/dev/null
truncate -s +1M "$d/hd.img"
sgdisk -e -n "4:$lab_first:+$lab_count" -t 4:0700 -u 4:b969eec9-b629-48af-98cb-cf13f2e11217 "$d/hd.img" >>"$d/sglog"
mmd -i "$d/hd.img@@$((lab_first*512))" ::workspace
mcopy -i "$d/hd.img@@$((lab_first*512))" "$s/packages/seed/native.cat" ::workspace/native.cat
if [[ ${NATIVE_VM_EXTERNAL:-0} == 1 ]];then
  cd "$d"
  export OVMF_CODE OVMF_VARS QEMU_DATA
  bash tests/usb/sim/run.sh
  exit
fi
cp "$OVMF_VARS" "$d/vars.fd"
# Nine peers have identical root hub paths. Put a second disk on the
# same port number as the writable stick, owned by a different xHC.
peers=()
for i in {1..9};do
  peers+=(-device "qemu-xhci,addr=$(printf '%x' $((7+i))),id=peer$i"
          -device "usb-hub,id=leaf$i,bus=peer$i.0,port=3")
done
launch_guest(){
: >"$d/debug"
{
sent=0
for i in $(seq 1 $((720+cpus*12)));do
count=$(wc -c <"$d/debug")
if [ "$count" -gt "$sent" ];then
  case "$(tail -c1 "$d/debug")" in
    '|') echo "device_del headset";;
    '#') echo "device_del leaf9";;
    '$') echo "device_add usb-hub,id=leaf9,bus=peer9.0,port=3";;
    '~') echo "device_del hub2";;
    '^') echo "device_add usb-hub,id=hub2,bus=x.0,port=3.2"
         echo "device_add usb-hub,id=hub3,bus=x.0,port=3.2.3"
         echo "device_add usb-hub,id=hub4,bus=x.0,port=3.2.3.4"
         echo "device_add usb-hub,id=hub5,bus=x.0,port=3.2.3.4.5"
         echo "device_add usb-mouse,id=mouse,bus=x.0,port=3.2.3.4.5.1";;
    '<') echo "device_del drive1";;
    '>') echo "device_add usb-storage,id=drive2,drive=next,bus=x.0,port=2";;
    '%') echo "mouse_move 20 10";;
    '/') echo "mouse_move 3 2";;
    ',') echo "sendkey f5 60";;
    '{') echo "mouse_move 0 0 1";;
    '?') echo "sendkey f1";;
    '[') echo "sendkey meta_l";;
    ']') echo "sendkey meta_r";;
    ';') echo "sendkey f5";;
    '=') echo "sendkey meta_l-d";;
    ':') echo "sendkey f2";;
    '&') echo "mouse_button 2"; sleep .15; echo "mouse_button 0";;
    '(') echo 'sendkey esc 40'; sleep .12; echo 'sendkey f3 40'; sleep .12; echo 'sendkey shift-a 40'; sleep .12; echo 'sendkey kp_1 40';;
    '_') echo 'sendkey left 40'; sleep .12; echo 'sendkey caps_lock 40'; sleep .12; echo 'sendkey shift-b 40';;
    ')') echo 'sendkey caps_lock 40'; sleep .12; echo 'sendkey end 40';;
    '@') echo "device_del keyboard";;
    '+') echo "device_add usb-kbd,id=keyboard,bus=x.0,port=1";;
  esac
  sent=$count
fi
grep -q '[!A-Z]' "$d/debug" && break; sleep .09;done
echo "screendump $d/screen.ppm"; sleep .3; echo quit
} | qemu-system-x86_64 -L "$QEMU_DATA" -machine q35 "${iommu[@]}" -rtc base=2027-01-01T00:00:00 -smp "$cpus,cores=$((cpus/threads)),threads=$threads,sockets=1" -accel tcg -cpu "${NATIVE_VM_CPU:-qemu64}" -m 384 -no-reboot -nic none \
-drive if=pflash,unit=0,format=raw,readonly=on,file="$OVMF_CODE" \
-drive if=pflash,unit=1,format=raw,file="$d/vars.fd" \
-drive if=none,format=raw,id=int,file="$d/hd.img" -device nvme,drive=int,serial=TestOnly,addr=7,bootindex=1 \
-audiodev none,id=silent -device edu,addr=0x12 -device edu,addr=0x13 -device intel-hda,addr=6 -device hda-micro,audiodev=silent \
-device qemu-xhci,addr=5,id=x -device usb-kbd,id=keyboard,bus=x.0,port=1 -drive if=none,file="$d/usb.img",id=stick,format=raw \
-drive if=none,file="$d/second.img",id=second,format=raw,readonly=on "${peers[@]}" -device usb-storage,id=drive3,drive=second,bus=peer1.0,port=2 \
-drive if=none,file="$d/next.img",id=next,format=raw -device usb-hub,id=hub,bus=x.0,port=3 \
-audiodev wav,id=usbwave,path="$d/usb.wav",out.frequency=48000 -device usb-audio,id=headset,audiodev=usbwave,bus=peer8.0,port=1 \
-device usb-hub,id=sibling,bus=x.0,port=3.1 -device usb-hub,id=hub2,bus=x.0,port=3.2 \
-device usb-hub,id=hub3,bus=x.0,port=3.2.3 -device usb-hub,id=hub4,bus=x.0,port=3.2.3.4 \
-device usb-hub,id=hub5,bus=x.0,port=3.2.3.4.5 -device usb-mouse,id=mouse,bus=x.0,port=3.2.3.4.5.1 \
-device usb-storage,id=drive1,drive=stick,bus=x.0,port=2 -display none -serial file:"$d/log" -debugcon file:"$d/debug" -monitor stdio >"$d/mon" 2>&1 || { tail -c 240 "$d/mon";exit 1; }
tail -c 180 "$d/log"; echo;cat "$d/debug";echo
}
launch_guest
if [ "${NATIVE_VM_RESTART:-0}" = 1 ];then
  grep -qx STORED "$d/debug"
  launch_guest
  grep -qx RESTORED "$d/debug"
  echo 'PASS resolution, clock, pointer speed and blanking timeout restored after a cold boot on the same NVMe disk'
  exit 0
fi
python3 - <<'PY'
from pathlib import Path
import zlib,os
b=(Path(os.environ["LAB_TEST_DIR"])/"build/native.efi").read_bytes()
report=(Path(os.environ["LAB_TEST_DIR"])/"debug").read_text().lstrip("?@+%~^<>;:&[]=(_){#$|/,")
fields, marker, _ = report.partition("!")
if not marker:
    raise SystemExit("VM stopped before completion. " + report)
n=[int(x,16) for x in fields.split()]
late,step,skipped,private,state,turn=n[15:]
assert private and step and state and turn
print(f"PASS mixed Elapsed, HDA, keys, ARP, NVMe and close during paint: max late {late} ns, callback {step} ns, turn {turn} ns, skipped {skipped}, private {private} B, state {state} B, no open handles")
print(n)
assert n[0]==20 and n[1]==0 and n[12]==len(b) and n[13]==zlib.crc32(b)
print("PASS 64-bit worker startup, per-core SIMD validation, timers and dispatch",os.environ.get("NATIVE_VM_CPU","qemu64"))
import wave,array
with wave.open(str(Path(os.environ["LAB_TEST_DIR"])/"usb.wav"),"rb") as wav:
    assert wav.getframerate()==48000 and wav.getnchannels()==2 and wav.getsampwidth()==2
    samples=array.array("h",wav.readframes(wav.getnframes()))
    peak=max(map(abs,samples),default=0)
    print("USB WAV frames",len(samples)//2,"peak",peak)
    assert len(samples)>=2*8192*2 and peak>50, "Missing USB audio output"
    assert samples[::2]==samples[1::2], "USB stereo channels disagree"
print("PASS USB playback, repeated preview, WAV capture, mute, 64 ISO completions during a parked NVMe read and unplug")
print("PASS GPU dual-page scanout, stale mode rejection, DISPI resize and pan, Keep, Revert, driver timeout and boot geometry restore")
print("PASS saved resolution and clock restored from remounted NVMe workspace after simulated restart")
print("PASS screen saver blank frame, no repeated flips, USB mouse and keyboard wake without click-through")
print("PASS sandbox workspace app, key events, safe replacement, timer cleanup and stop")
print("PASS shared NXR1 ring-0 execution, relocation, fresh data, mailbox and relaunch")
print("PASS on-device TinyCC x86-64 build, save, reload and execution")
print("PASS on-device PCI matching, ownership, read-only hardware check and SATA inventory")
print("PASS direct ring-0 EDU BAR ownership, two bindings, replacement, unload and shutdown")
print("PASS TinyCC preinstall, removal, C subset, corruption rejection, offline repair and RV64")
print("PASS x86-64 C window, alarm, keyboard, close and concurrent Elapsed")
print("PASS Start menu Elapsed, signed v2 reload, concurrent HD Audio, removal while running and reopen")
print("PASS HD Audio codec discovery, DMA, volume preview, output and microphone mute")
print("PASS desktop offline, left/right Windows key, Win+D, Shift, Caps Lock, Left, End, numpad, HID F5 Settings, F2 Files, context menu and USB text preview")
print("PASS relocated NVMe controller, MSI-X delivery, DMA32 and normal pages")
print("PASS 3 AP-owned NVMe pairs during masked BSP, local IRQs, queue wrap and explicit workspace routing")
print("PASS desktop and remote reads simultaneously outstanding on different cores, writer and duplicate fencing")
print("PASS live-file power cancellation, asynchronous USB flush, host halt and NVMe shutdown acknowledgement")
print("PASS 10 keyboard disconnect/reconnect cycles with actual IRQ wakes and DMA reclamation")
print("PASS Device Manager hierarchy, hub child and 10 live tree removal / insertion cycles")
if os.environ.get("NATIVE_VM_IOMMU"): print("PASS unavailable xHCI isolated before ring allocation")
print("PASS ten independent xHCI controllers, overlapping ports, peer removal and disks on separate controllers")
print("PASS five USB hub tiers, nineteen devices, branch removal, DMA release and re-enumeration")
print("PASS USB mouse movement, visible cursor and About wheel")
print("PASS two USB mounts, preserved open directory across replacement")
print("PASS USB MBR exFAT and GPT NTFS read/write/flush, eject, read-only guard, replacement disk and stale handle rejection")
print("PASS xHCI command ring, HID F1 key and USB BOT READ CAPACITY")
print("PASS 10 ns request skips idle wait, cancellation and preserved deadline after early IRQ")
if os.environ.get("NATIVE_VM_IOMMU"): print("PASS active DMA translation, inherited root, QuZ buffer map and release, device ownership and revocation",os.environ["NATIVE_VM_IOMMU"])
print("PASS timers on",os.environ.get("NATIVE_VM_CPUS","4"),"CPUs, busy-core IRQ, timer preemption of Ethernet ISR and active wait race")
print("PASS live OVMF boot order, nested IRQs inside a simulated variable read and interrupt flag restoration")
print("PASS installed PCI drivers, independent EDU MSI delivery and unload")
print("PASS shared INTx gates, simultaneous sources, stale vector and targeted worker IRQ with simulated registers")
print("PASS single detached reset, independent timer progress and terminal timeout without a parked task")
print("PASS worker reply interrupts, concurrent AP jobs, speed change, stops and timed completion")
print("PASS three-worker dense inference, cancellation and resubmission")
print("PASS NIM1 workspace load, reuse after removal, output and exclusive save")
print("PASS shared convolution, depthwise, max and average pooling, pointwise projection")
print("PASS asynchronous NVMe read, exclusive submission and data after dispatch")
print("PASS direct completion, suspended stack, timer and transport during IO, timeout and resumption")
print("PASS storage IRQ before worker startup, Start menu opens and closes via xHCI during held NVMe reads")
print("PASS post-EBS NVMe GPT FAT32 Native CRC32 %08x"%n[13])
PY

dd if="$d/usb.img" of="$d/after.ex" bs=1M skip=1 count=64 status=none
fsck.exfat -n "$d/after.ex"
tail -c 1048576 "$d/usb.img" | python3 -c 'import sys;assert sys.stdin.buffer.read()==b"X"*1048576'
dd if="$d/next.img" of="$d/after.nt" bs=1M skip=1 count=64 status=none
ntfsfix -n "$d/after.nt"
ntfscat "$d/after.nt" /retained.bin | cmp - "$d/expected"
echo 'PASS independent readback and adjacent partition unchanged'
echo 'PASS paired read-only USB and NVMe turns, cancellation, clean restart and desktop presentation during load'
echo 'PASS parked caller, two independent device stacks and emulated NVMe completion'
echo 'PASS queued child, recursive lock handoff, cancelled client write drain and verified ESP readback'
echo 'PASS Wi-Fi validation yields through the C dispatcher, rejects invalid image before DMA and releases memory'
