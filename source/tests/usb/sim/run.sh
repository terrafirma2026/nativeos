#!/bin/bash
# Runs in the private VM directory created by check-storage.sh.
set -eu
: "${S3_CC:=xtensa-esp32s3-elf-gcc}"
: "${S3_QEMU:=qemu-system-xtensa}"
export S3_QEMU
for role in 0 1;do
  "$S3_CC" -mabi=call0 -mtext-section-literals -Os -DFRONT=$role -I. -nostdlib -ffreestanding \
    -T tests/usb/sim/xtensa.ld tests/usb/sim/s3.c -o "s3-$role.elf"
done
for unplug in controller source direct;do
  UNPLUG=$unplug python3 -u tests/usb/sim/bus.py
done
