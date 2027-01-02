#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
source ./fixture.sh -DCHECK_DIRECTORY_BATCH -Wl,--wrap=ws_remote_next,--wrap=ws_remote_io
truncate -s 2G data.img
truncate -s 260M esp.img
mkfs.fat -F32 -s32 -n LABDATA data.img >/dev/null
mkfs.fat -F32 -s1 esp.img >/dev/null
mmd -i data.img ::workspace ::workspace/tests ::workspace/batch
head -c 131072 /dev/urandom >traffic.bin
mcopy -i data.img traffic.bin ::workspace/tests/traffic.bin
# The first entries are valid FAT names outside Native's ASCII subset.
mkdir entries
for i in {01..24}; do touch "entries/!BAD$i.TXT"; done
for i in {01..64}; do touch "entries/ITEM$i.TXT"; done
LC_ALL=C mcopy -i data.img entries/* ::workspace/batch
mmd -i esp.img ::EFI ::EFI/OptiPlexLab
printf fixture > native.efi
mcopy -i esp.img native.efi ::EFI/OptiPlexLab/Native.efi
export LAB_TEST_WORKSPACE="$PWD/data.img" LAB_TEST_ESP="$PWD/esp.img"
printf 'removable-one' >one.txt
mcopy -i data.img one.txt ::workspace/local.txt
printf 'removable-two' >two.txt
truncate -s 32M one.img
truncate -s 64M two.img
mkfs.fat -F16 one.img >/dev/null
mkfs.fat -F32 two.img >/dev/null
mcopy -i one.img one.txt ::sample.txt
mcopy -i two.img two.txt ::sample.txt
truncate -s 64M nt.img
truncate -s 64M ex.img
mkntfs -FQ -s 512 nt.img >/dev/null 2>&1
ntfscp -f nt.img one.txt /sample.txt
# Force more than a turn of skipped NTFS names across multiple index blocks.
for i in {01..72}; do
 LC_ALL=C.UTF-8 ntfscp -f nt.img one.txt "/ignored-$i-"$'\xc2\xb5'
done
mkfs.exfat ex.img >/dev/null
cp one.img protected.img
cp nt.img dirty.img
cp one.img fail.img
# Set VOLUME_IS_DIRTY in both copies of record 3 on a disposable image.
python3 - <<'DIRTY'
import struct
with open("dirty.img","r+b") as f:
    b=f.read(512)
    cluster=512*b[13]
    record=1<<(256-b[64]) if b[64]>127 else cluster*b[64]
    for off in (48,56):
        start=struct.unpack_from('<Q',b,off)[0]*cluster+3*record
        f.seek(start); r=f.read(record); assert r[:4]==b"FILE"
        k=struct.unpack_from('<H',r,20)[0]
        while struct.unpack_from('<I',r,k)[0]!=0x70:
            length=struct.unpack_from('<I',r,k+4)[0]
            assert 24<=length<=len(r)-k
            k+=length
        field=k+struct.unpack_from('<H',r,k+20)[0]+10
        assert field+2<=record and not r[field]
        f.seek(start+field);f.write(b'\1')
DIRTY
sha256sum protected.img dirty.img >usb.hash
export LAB_TEST_DIRTY="$PWD/dirty.img" LAB_TEST_FAIL="$PWD/fail.img"
export LAB_TEST_NT="$PWD/nt.img" LAB_TEST_EX="$PWD/ex.img" LAB_TEST_PROTECTED="$PWD/protected.img"
export LAB_TEST_USB="$PWD/one.img" LAB_TEST_USB2="$PWD/two.img"
start_server
client -i good lab@192.0.2.2 status | grep 'NativeOS .*UEFI boot services exited'
# Throttle the primary so an independent SSH status call must complete
# in the middle of a real download. Gate on file progress, not a fixed delay.
mkfifo commands
exec 9<>commands
transfer(){
 timeout -s KILL "${TRANSFER_LIMIT:-30}" sftp -q -F /dev/null -b - -i good -o BatchMode=yes -o IdentitiesOnly=yes "$@" \
  -o StrictHostKeyChecking=yes -o UserKnownHostsFile=hosts -P 2222 lab@192.0.2.2
}
transfer -B 4096 -R 2 -l 256 <commands >primary.log &
primary=$!
printf 'put one.txt /workspace/tests/held.txt\nget /workspace/tests/traffic.bin during.bin\n' >&9
for i in {1..250};do
 test -s during.bin && break
 sleep .02
done
test -s during.bin
client -i good lab@192.0.2.2 status | grep 'NativeOS .*UEFI boot services exited'
test "$(stat -c%s during.bin)" -lt "$(stat -c%s traffic.bin)"
client -i good lab@192.0.2.2 net | grep 'RTL8168H'
if client -i other lab@192.0.2.2 status 2>denied;then exit 1;fi
grep -i 'Permission denied' denied
if client -i good lab@192.0.2.2 'write /workspace/tests/held.txt blocked' 2>busy;then exit 1;fi
grep -q 'Primary console busy' busy
if printf 'ls /\nbye\n' | transfer >second.log 2>&1;then exit 1;fi
printf 'reboot\nio test\nstatus\nexit\n' | client -i good lab@192.0.2.2 >observer
grep -q 'Read only' observer
grep -q 'NativeOS .*UEFI boot services exited' observer
printf 'get /workspace/tests/held.txt after.txt\nrm /workspace/tests/held.txt\nrm /workspace/tests/traffic.bin\nbye\n' >&9
wait "$primary"
exec 9>&-
cmp one.txt after.txt
cmp traffic.bin during.bin
echo 'PASS simultaneous SFTP and SSH observers, separate authentication, write and reboot isolation'
# Stop the test client mid-download with multiple reads outstanding. A fresh
# client must regain file ownership and be able to read and delete the file.
head -c 3110400 /dev/urandom >frame.nv
printf 'put frame.nv /workspace/tests/frame.nv\n' | transfer
if printf 'get /workspace/tests/frame.nv partial.nv\n' | TRANSFER_LIMIT=1 transfer -l 2048 -R 64; then exit 1; fi
test -s partial.nv
test "$(stat -c%s partial.nv)" -lt "$(stat -c%s frame.nv)"
printf 'get /workspace/tests/frame.nv complete.nv\nrm /workspace/tests/frame.nv\n' | transfer -R 64
cmp frame.nv complete.nv
echo 'PASS interrupted pipelined download, release and full 1080p readback'
client -i good lab@192.0.2.2 'simd' | grep 'SIMD fixture'
client -i good lab@192.0.2.2 'mem copy' | grep 'Copy fixture'
client -i good lab@192.0.2.2 'mem latency' | grep 'Latency fixture'
client -i good lab@192.0.2.2 nvme | grep 'NVMe 15b7:5030'
client -i good lab@192.0.2.2 'store list' >storeout
test "$(grep -c ' | installed ' storeout)" = 4
if grep -q 'tinycc' storeout;then exit 1;fi
if client -i good lab@192.0.2.2 'store install tinycc' >storeout;then exit 1;else test "$?" = 1;fi
echo 'PASS Store hides TinyCC on builds without the compiler'
client -i good lab@192.0.2.2 fs > fsinfo
grep 'Native.efi 268928 bytes CRC32 dd76d266' fsinfo
python3 - <<'PYTEST'
import struct
for label, path in [('Workspace','data.img'),('EFI','esp.img')]:
    with open(path,'rb') as f:
        b = f.read(512)
        sector, cluster, reserved, copies = struct.unpack_from('<HBHB',b,11)
        length, fat = struct.unpack_from('<II',b,32)
        clusters = (length-reserved-copies*fat)//cluster
        f.seek(reserved*sector+8)
        empty = sum((v & 0x0fffffff)==0 for v, in struct.iter_unpack('<I',f.read(4*clusters)))
    expected = f'{label} | {empty*sector*cluster} bytes free / {clusters*sector*cluster} bytes usable'
    assert expected in open('fsinfo').read(), expected
    print(expected)
PYTEST
check_console

client -i good lab@192.0.2.2 'ls /' | grep workspace
client -i good lab@192.0.2.2 'ls /' | grep usb2
client -i good lab@192.0.2.2 'ls /workspace/batch' >cli-list
check_list(){
 test "$(grep -ic 'ITEM[0-9][0-9]\.TXT' "$1")" = 64
 if grep -qi '!BAD' "$1"; then exit 1; fi
}
check_list cli-list
client -i good lab@192.0.2.2 'cat /usb/sample.txt' | grep removable-one
client -i good lab@192.0.2.2 'cat /usb2/sample.txt' | grep removable-two
client -i good lab@192.0.2.2 'write /usb/text.txt from-ssh'
client -i good lab@192.0.2.2 'ls /usb3' >nt-list
test "$(grep -ci 'sample.txt' nt-list)" = 1
if grep -qi 'ignored-' nt-list; then exit 1; fi
client -i good lab@192.0.2.2 'cat /usb3/sample.txt' | grep removable-one
client -i good lab@192.0.2.2 'write /usb3/new.txt from-ssh'
client -i good lab@192.0.2.2 'cat /usb3/new.txt' | grep from-ssh
client -i good lab@192.0.2.2 'write /usb4/exfat.txt from-ssh'
if client -i good lab@192.0.2.2 'write /usb5/test.txt blocked';then exit 1;fi
client -i good lab@192.0.2.2 'cat /usb6/sample.txt' | grep removable-one
if client -i good lab@192.0.2.2 'write /usb6/test.txt blocked';then exit 1;fi
if client -i good lab@192.0.2.2 'write /usb7/test.txt fail-sync';then exit 1;fi
if client -i good lab@192.0.2.2 'write /usb7/retry.txt blocked';then exit 1;fi
client -i good lab@192.0.2.2 'write /efi/EFI/test.txt from-ssh'
client -i good lab@192.0.2.2 'cat /efi/EFI/test.txt' | grep from-ssh
head -c 198113 /dev/urandom > upload.bin
head -c 175701 upload.bin > resume.bin
cat >batch <<'BATCH'
pwd
ls /
ls /workspace
ls -1 /workspace/batch
ls /efi/EFI
get /usb/sample.txt first.txt
get /usb2/sample.txt second.txt
-put upload.bin /usb5/reject.bin
-rm /usb5/sample.txt
-mkdir /usb5/reject
-rename /usb5/sample.txt /usb5/oops.txt
-rename /usb/sample.txt /usb2/cross.txt
put upload.bin /usb2/new.bin
get /usb2/new.bin fat32.bin
ls /usb3
-rm /usb6/sample.txt
-put upload.bin /usb6/fail.bin
mkdir /usb3/test
put upload.bin /usb3/test/input.bin
rename /usb3/test/input.bin /usb3/test/final.bin
ls /usb3/test
get /usb3/test/final.bin ntfs.bin
put upload.bin /usb3/retained.bin
rm /usb3/test/final.bin
rmdir /usb3/test
mkdir /usb4/test
put upload.bin /usb4/test/input.bin
rename /usb4/test/input.bin /usb4/test/final.bin
get /usb4/test/final.bin exfat.bin
rm /usb4/test/final.bin
rmdir /usb4/test
mkdir /workspace/tests/sub
put upload.bin /workspace/tests/sub/file.bin
get /workspace/tests/sub/file.bin workspace.bin
put upload.bin /efi/EFI/data.bin
get /efi/EFI/data.bin efi.bin
reget /efi/EFI/data.bin resume.bin
rename /efi/EFI/data.bin /efi/EFI/moved.bin
get /efi/EFI/moved.bin efi2.bin
get /efi/EFI/test.txt text.txt
rm /efi/EFI/moved.bin
rm /efi/EFI/test.txt
rm /workspace/tests/sub/file.bin
rmdir /workspace/tests/sub
bye
BATCH
timeout 30 sftp -B 98304 -o RekeyLimit=64K -F /dev/null -b batch -i good -o BatchMode=yes -o StrictHostKeyChecking=yes -o UserKnownHostsFile=hosts -P 2222 lab@192.0.2.2 | tee sftp-list
check_list sftp-list
echo 'PASS bounded SSH and SFTP directory listing, including skipped names'
cmp one.txt first.txt
cmp two.txt second.txt
client -i good lab@192.0.2.2 'check /usb4' | grep '1 entries 0 unreferenced'
for mount in /usb /usb2 /usb8; do
  if client -i good lab@192.0.2.2 "eject $mount"; then exit 1; else test "$?" = 1; fi
done
for mount in /usb1 /usb0 /usb9 /usb20 /usb4/test; do
  if client -i good lab@192.0.2.2 "check $mount"; then exit 1; else test "$?" = 127; fi
done
echo 'PASS mount command parsing and typed failure status'
sha256sum -c usb.hash
echo 'PASS protected FAT, dirty NTFS unchanged, failed flush reported and blocked'
cmp upload.bin fat32.bin
cmp upload.bin ntfs.bin
cmp upload.bin exfat.bin
ntfscat nt.img /retained.bin >independent.bin
cmp independent.bin upload.bin
ntfsfix -n nt.img
fsck.exfat -n ex.img
fsck.fat -n one.img
fsck.fat -n two.img
echo 'PASS SSH and SFTP removable FAT16, FAT32, NTFS and exFAT, read-only guard'
cmp upload.bin workspace.bin
cmp upload.bin efi.bin
cmp upload.bin resume.bin
cmp upload.bin efi2.bin
grep from-ssh text.txt
if client -i good lab@192.0.2.2 'ls /efi/../workspace';then exit 1;fi
client -i good lab@192.0.2.2 'boot list' |grep BootOrder
client -i good lab@192.0.2.2 'boot order 0001 0000' |grep 'BootOrder 0001 0000'
client -i good lab@192.0.2.2 'boot next 0001' |grep 'BootNext 0001'
client -i good lab@192.0.2.2 'boot clear-next' |grep 'BootNext unset'
fsck.fat -n data.img
fsck.fat -n esp.img
echo "PASS dual-volume SFTP round trips, SSH writes and boot commands"
echo 'PASS alternate-stack TCP progress during SSH and SFTP block waits'
