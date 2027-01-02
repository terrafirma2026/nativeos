# External USB controller simulation

Four QEMU processes use private socket pairs. Both x86 guests boot the same
NativeOS image with independent disk snapshots. The Xtensa guests run separate
freestanding C images from SRAM.

```text
Synthetic source ↔ NativeOS controller (Dell role, xHCI port 2)
                        ↕ xHCI port 1
                      S3 A (USB device)
                        ↕ UART
                      S3 B (USB device)
                        ↕ xHCI
                   NativeOS receiver (Ryzen role)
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
a boot mouse. A separate virtual vendor device on the controller guest's
second port returns received bytes and generates a single fixed report.
The test checks the traffic at both USB hosts and compares both bus traces.
The harness unplugs each side independently in two composite runs. A third
run uses a single vendor function with the same endpoints on both buses.
In this run the receiver reads the device and configuration from the source
over EP0, including the bus discovery reads before configuration. The test
compares request fields and replies on both sides. Each repeated function
descriptor read gets fresh random bytes from the synthetic source.

| Check | Expected |
| --- | --- |
| Active endpoint discovery | Source 03, 83, 84 map to 01, 81, 82 |
| Single vendor function | Device and configuration bytes match, endpoints 01, 81, 82 unchanged |
| Live EP0 | Two fresh function descriptors, 13-byte vendor OUT and short IN |
| Bulk echo | 9, 58 and 64 bytes, unchanged |
| Framing | 58 payload bytes fill 64 with the reply header, followed by a zero-length packet |
| Mouse | One report `00 03 FE` with no buttons, X +3 and Y −2 |
| Controller removal | Host routes stop and the old pipe is invalid |
| Source removal | Device requests drain and the peripheral disconnects |
| Streaming alternate | After source removal the simulated bus selects alternate 1 and checks a random 37-byte ISO OUT to IN loop |

The S3 PIO fixtures accept only the three declared profiles and a fixed
interrupt report. The composite profile describes its own mouse interface.
The ISO check drives S3 B with simulated tokens after the receiver halts.
It does not measure a continuous stream from a source device.
The fixtures exercise register logic in SRAM. Physical timing, power,
DMA and board interrupts need separate hardware tests.
The two virtual PC roles use NativeOS. This test does not boot Windows.

Run `bash tests/usb/dwc3.sh` for the same routes on DWC2 and DWC3
register models in ARM64 QEMU with a synthetic host class. These tests run separately from
the four-guest chain. The USB suite also checks two simultaneous external
controllers, incompatible versions, short arenas, cancellation and removal.
