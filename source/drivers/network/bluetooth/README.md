# Bluetooth LE

Choose **Settings → Bluetooth → Scan**. Each controller has its own command queue, results and scan state. **Next radio** changes the selected controller. **Stop** leaves its results visible. The console accepts `bluetooth`, `bluetooth scan` and `bluetooth stop` for the selected radio.

The [HCI layer](hci.h) requests scan responses and combines advertising reports by address and address type. A complete name takes precedence over a shortened name. When a peer supplies neither, Settings uses a short address label. This is LE discovery only. Pairing, profiles and audio are separate work.

The [USB transport](../../usb/classes/bluetooth.h) binds through the shared xHCI class engine. Each attachment owns its endpoints, DMA requests and deadline. Use `usb` to see the port, firmware progress and the failed command and endpoint if a transfer fails.

## Intel 8265

The 8087:0a2b bootloader with hardware variant 12 and revision 16 reads these files from the mounted workspace.

| Path | Purpose |
| --- | --- |
| `/workspace/firmware/ibt-12-16.sfi` | [Intel controller firmware](https://kernel.googlesource.com/pub/scm/linux/kernel/git/firmware/linux-firmware/+/refs/heads/main/intel/ibt-12-16.sfi) |
| `/workspace/firmware/ibt-12-16.ddc` | [Optional device configuration](https://kernel.googlesource.com/pub/scm/linux/kernel/git/firmware/linux-firmware/+/refs/heads/main/intel/ibt-12-16.ddc) |

NativeOS loads the firmware into controller RAM on a cold start. A warm restart can find the controller already operational. Other revisions need their own matching firmware support. Firmware files are external to this repository.

Protocol references include the [Bluetooth HCI specification](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core_v7.0/out/en/host-controller-interface/host-controller-interface--hci--functional-specification.html), [Intel boot sequence](https://github.com/torvalds/linux/blob/v6.8/drivers/bluetooth/btintel.c) and [xHCI transfer recovery](https://github.com/torvalds/linux/blob/v6.8/drivers/usb/host/xhci-ring.c#L2529-L2538).
