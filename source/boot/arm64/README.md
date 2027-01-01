# ARM64 runtime

[Pi 4](../../boards/raspberry-pi-4/README.md) is the current board. Its [build script](../../boards/raspberry-pi-4/build.sh) passes the board directory, CPU, output directory and firmware filename to [the ARM64 build](build.sh). The compiler selects the board headers and links one board implementation into the image.

| Shared code | Board responsibilities |
| --- | --- |
| [Entry](entry.S) and [linker](link.ld) | Supply one [layout](../../boards/raspberry-pi-4/layout.h) for the load address, DMA range and CPU numbering. The boot CPU maps to index zero. |
| [Startup](start.h), [memory](memory.h) and [device tree](tree.h) | Discover controllers, select RAM reserved for NativeOS and provide the framebuffer. The RAM total shown in Settings is separate from the allocator range. |
| [Events](events.h) and [workers](workers.h) | Route interrupts, report pending work and deadlines, release secondary cores and signal them. |
| [Desktop](desktop.c) and [I/O](runtime.h) | Bind the controller drivers, expose inventory and choose workspace storage. |

The current memory map uses 2 MiB blocks in one 1 GiB bank for cached RAM and the uncached DMA pool. A board must keep that region clear of firmware reservations. The [Pi DMA adapter](../../boards/raspberry-pi-4/dma.h) handles peripheral bus aliases.

Run the [Pi tests](../../boards/raspberry-pi-4/README.md) after changing shared code. They include a synthetic device tree with both 32-bit and 64-bit address cells.
