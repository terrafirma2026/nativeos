# NativeOS drivers

On PCs, [PCI discovery](pci/scan.h) assigns one slot per bus, device and function. Firmware and direct discovery reuse that slot. The [registry](registry.h) matches candidates. [Installed drivers](modules/README.md) and Device Manager share the [ownership checks](bind.h).

The slot identifies the [DMA domain](../core/memory/domain.h) and [USB host](usb/host/bind.h) for the boot. USB children can detach without renumbering controllers. DMA admission still checks the live endpoint. Both PC desktops [drain drivers and stop storage](stop.h) before reset.

| Hardware | Source | Tests |
| --- | --- | --- |
| PCI and VirtIO | [Discovery, configuration and transport](pci) | [Interrupt routing](../tests/core/intx_test.c), [VM](../tests/vm) |
| ARM64 PCIe | [Direct endpoints](pci/direct.h), [DesignWare bridges](pci/designware.h), [RK3588 ports](pci/rk3588.h) | [NVMe and both Ethernet links](../boards/orange-pi-5-plus/pci_test.h) |
| Storage | [NVMe](storage/nvme), [SATA AHCI](storage/ahci), [SD](storage/sd) | [Storage](../tests/storage), [worker queues](../tests/cpu/owner_test.c) |
| Network adapters | [Ethernet](network/ethernet), [Wi-Fi](network/wifi), [Bluetooth LE](network/bluetooth) | [Network](../tests/network), [Wi-Fi](../tests/wifi), [USB radios](../tests/usb/bridges_test.c) |
| USB | [Host](usb/host), [xHCI](usb/xhci), [DWC3](usb/dwc3), [device mode](usb/DEVICE.md), [classes](usb/classes) | [USB](../tests/usb) |
| USB bridges | [FT600/601 FIFO](usb/classes/ft60x.h), [CH347T UART and JTAG transport](usb/classes/ch347.h) | [Simulated transfers and detach](../tests/usb/bridges_test.c) |
| Graphics | [Display drivers](gpu/README.md), [Intel](gpu/intel) | [Graphics](../tests/gpu) |
| Audio | [HD Audio](audio/README.md), [USB audio](usb/classes/audio), [RK3588 I²S](audio/rk3588.h), [HDMI I²S](audio/rk3588_hdmi.h), [HDMI playback](audio/rk3588_hdmi_tx.h), [ES8388](audio/es8388.h) | [Audio](../tests/audio), [Orange Pi](../boards/orange-pi-5-plus/audio_test.h) |
| DMA | [PL330](dma/pl330.h) | [Sequencer](../tests/dma) |
| Input | [PS/2 and input routing](input), [USB HID](usb/classes/hid), [NEC infrared](input/nec.h) | [Input and hot-plug](../tests/usb), [Orange Pi remote](../boards/orange-pi-5-plus/ir_test.h) |
| ARM interrupts and serial | [GICv2](board/gicv2.h), [GICv3](board/gicv3.h), [UART](board/arm_serial.h), [xHCI routing](usb/xhci/arm_irq.h) | [ARM64 runtime and tests](../boot/arm64/README.md) |
| Board peripherals | [GPIO, SPI, entropy and cooling](board), [GPIO interrupts](board/rk3588_gpio.h), [activity LED](board/rk3588_led.h), [analog buttons](input/adc_keys.h) and [SARADC](board/rk3588_saradc.h), [I²C](board/i2c_rk3x.h), [ARM clock](board/arm_rtc.h) | [Pi 4 registers](../boards/raspberry-pi-4/register_test.c), [Jack, HDMI and LED](../boards/orange-pi-5-plus/gpio_test.h), [ADC threshold interrupts](../boards/orange-pi-5-plus/adc_test.h), [RK3588 sensors and PWM](../boards/orange-pi-5-plus/thermal_test.h), [HYM8563](../boards/orange-pi-5-plus/rtc_test.h), [CMOS RTC](../tests/platform/rtc_test.c) |

Keep controller registers and completion checks in the driver. Use the [shared DMA and interrupt APIs](../core/ENGINE.md#adding-a-driver) for queue ownership, deadlines and buffer lifetime. Filesystem code belongs in [filesystem](../filesystem), packet protocols in [network](../network), and drawing in [display](../display).
