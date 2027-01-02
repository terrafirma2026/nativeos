# External USB controller simulation

Four QEMU processes use private socket pairs. Both x86 guests boot the same
NativeOS image with independent disk snapshots. The Xtensa guests run separate
freestanding C images from SRAM.

```text
NativeOS sender  →  xHCI  ↔  S3 device A
                               ↕ UART
NativeOS receiver ← xHCI  ↔  S3 device B
```

[bus.py](bus.py) translates QEMU usbredir requests to the functional S3
USB peripheral model. Descriptors come from guest memory. The test bus has
no host USB passthrough, network listener or desktop input connection.

Run from `source` with the ordinary storage VM prerequisites, Python 3,
an Xtensa GCC toolchain and a QEMU Xtensa build exposing the
`esp32s3-usb.chardev` PIO test interface. Standard CPU emulation alone
is insufficient. Set `S3_QEMU` and `S3_CC` to the executables when they
are outside PATH.

```sh
NATIVE_VM_EXTERNAL=1 NATIVE_VM_CPU=max bash check-storage.sh
```

The controller guest discovers a vendor interface and sends a version query.
The second S3 supplies the endpoint masks. The guest then configures the
test profile. The receiver selects it and binds a bulk test interface and
a boot mouse. Both USB hosts and the bus verify the payloads.

| Check | Expected |
| --- | --- |
| Bulk echo | 9, 58 and 64 bytes, unchanged |
| Framing | 58 payload bytes fill 64 with the reply header, followed by a zero-length packet |
| Mouse | One report `00 03 FE` with no buttons, X +3 and Y −2 |
| Removal | Controller withdrawn and stale submission rejected |

The S3 PIO fixtures only accept the fixed simulation profile and report.
They exercise register logic using a test loop, without physical timing,
power, DMA or board-specific interrupt validation. They are not flash images.
The two virtual PC roles use NativeOS. This test does not boot Windows.

Run `bash tests/usb/dwc3.sh` for the same relay on the DWC2 and DWC3
register models in ARM64 QEMU. These are controller tests, separate from
the four-guest chain. The USB suite also checks two simultaneous external
controllers, incompatible versions, short arenas, cancellation and removal.
