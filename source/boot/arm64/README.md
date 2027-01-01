# ARM64 runtime

[Raspberry Pi 4](../../boards/raspberry-pi-4/README.md) and [Orange Pi 5 Plus](../../boards/orange-pi-5-plus/README.md) use separate board ports. Each build script passes the board directory, CPU, output directory and firmware filename to [the ARM64 build](build.sh). The compiler selects the board headers and links one board implementation into the image.

| Shared code | Board responsibilities |
| --- | --- |
| [Entry](entry.S) and [linker](link.ld) | Supply one [layout](../../boards/raspberry-pi-4/layout.h) for the load address, DMA range and CPU numbering. The boot CPU maps to index zero. |
| [Startup](start.h), [memory](memory.h) and [device tree](tree.h) | Discover controllers, select RAM reserved for NativeOS and provide the framebuffer. The RAM total shown in Settings is separate from the allocator range. |
| [Events](events.h) and [workers](workers.h) | Route interrupts, report pending work and deadlines, release secondary cores and signal them. |
| [Desktop](desktop.c) and [I/O](runtime.h) | Bind the controller drivers, expose inventory and choose workspace storage. |

## Where a driver fits

The board selects the controller from the device tree. Both boards use [one decoder](tree.h) for device-tree interrupt lists. Use `spi` for the first line, `spi_at` for a channel index or `named_spi` for a named signal. Each returns the GIC interrupt ID or zero if the parent, format or trigger is unsupported. Only level-high shared peripheral interrupts are accepted here. Drivers keep their own checks for channel wiring and controller readiness.

The [GICv2](../../drivers/board/gicv2.h) and [GICv3](../../drivers/board/gicv3.h) drivers implement the same interrupt operations. The [common entry](events.h) handles the one-shot timer and [serial input](../../drivers/board/arm_serial.h) and dispatches other lines to the board's devices. It returns the original acknowledgement token to the interrupt controller.

The [xHCI interrupt driver](../../drivers/usb/xhci/arm_irq.h) binds one dedicated line per host on both boards. The Pi 4 PCIe bridge and Orange Pi DWC3 expose different register windows. Both use the [same USB stack](usb.h). Discovery alone never authorizes a DMA transfer.

The current memory map uses 2 MiB blocks in one 1 GiB bank for cached RAM and the uncached DMA pool. A board must keep that region clear of firmware reservations. The [Pi DMA adapter](../../boards/raspberry-pi-4/dma.h) handles peripheral bus aliases.

Run the [Pi 4 tests](../../boards/raspberry-pi-4/README.md) and [Orange Pi tests](../../boards/orange-pi-5-plus/README.md#validation) after changing shared code. They include a synthetic device tree with both 32-bit and 64-bit address cells.
