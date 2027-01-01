# NativeOS drivers

Start with [the registry](registry.h) to match a PCI device, [binding](bind.h) to see which driver owns it, and [the engine](engine.h) for startup and shutdown. [Installed drivers](modules/README.md) use the same ownership checks.

| Hardware | Source | Tests |
| --- | --- | --- |
| PCI and VirtIO | [Discovery, configuration and transport](pci) | [Interrupt routing](../tests/core/intx_test.c), [VM](../tests/vm) |
| Storage | [NVMe](storage/nvme), [SATA AHCI](storage/ahci), [SD](storage/sd) | [Storage](../tests/storage), [worker queues](../tests/cpu/owner_test.c) |
| Network adapters | [Ethernet](network/ethernet), [Wi-Fi](network/wifi) | [Network](../tests/network), [Wi-Fi](../tests/wifi) |
| USB | [Host](usb/host), [xHCI](usb/xhci), [device mode](usb/DEVICE.md), [classes](usb/classes) | [USB](../tests/usb) |
| Graphics | [Display drivers](gpu/README.md), [Intel](gpu/intel) | [Graphics](../tests/gpu) |
| Audio | [HD Audio](audio/README.md), [USB audio](usb/classes/audio) | [Audio](../tests/audio) |
| Keyboard and mouse | [PS/2 and input routing](input), [USB HID](usb/classes/hid) | [Input and hot-plug](../tests/usb) |
| Board peripherals | [GPIO, I2C, SPI, RTC and hardware entropy](board) | [Pi 4 register tests](../boards/raspberry-pi-4/register_test.c), [RTC](../tests/platform/rtc_test.c) |

Keep controller registers and completion checks in the driver. Use the [shared DMA and interrupt APIs](../core/ENGINE.md#adding-a-driver) for queue ownership, deadlines and buffer lifetime. Filesystem code belongs in [filesystem](../filesystem), packet protocols in [network](../network), and drawing in [display](../display).
