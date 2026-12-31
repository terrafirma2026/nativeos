# USB transfer engine

The [USB 2.0 specification](https://www.usb.org/document-library/usb-20-specification) defines transfers, descriptors and bus behaviour. The [xHCI specification](https://www.intel.com/content/dam/www/public/us/en/documents/technical-specifications/extensible-host-controler-interface-usb-xhci.pdf) defines host rings, endpoint contexts and the controller's scheduling contract. Queue depth and callback budgets are NativeOS policy. This implementation is under development. It has no USB-IF compliance result.

## Two independent roles

| Role | Controller | Where data goes |
| --- | --- | --- |
| Host | xHCI, including root and external hubs | IN receives from a peripheral. OUT sends to it. |
| Device | DWC2 on Pi 4 USB-C | IN sends to the attached computer. OUT receives from it. |

An endpoint address belongs to one device on one bus. A hub routes traffic to the addressed child. It has its own control endpoint and interrupt IN status endpoint. EP0 stays with the owner of each bus. Host discovery does not connect the device port or select a device profile. Moving data between roles requires an explicit application and separate DMA ownership.

## Transfers

[transfer.h](transfer.h) defines the wire types, USB 2.0 payload checks and caller-owned queues. Each endpoint direction has its own FIFO. Submission and detaching an entire stopped chain take constant time. There is no software queue depth limit. RAM, DMA addressing and the controller's physical ring or FIFO still constrain active transfers.

1. Zero-initialize a `UsbTransfer`. Set `data`, `bytes`, `done` and optionally `context`. Supply storage accessible to the selected controller.
2. Submit once. A successful submission hands the request and its buffer to that controller. The next request can start before the previous callback runs.
3. Wait for `done` before changing, reusing or freeing the request or buffer. The callback receives the actual byte count. A short receive can succeed. A failed head reports an error and the untouched tail returns cancelled.
4. Keep callbacks short. Ready endpoint queues rotate after each callback, with up to eight returns per foreground dispatch. Reset and removal may generate callbacks over many turns. The endpoint can be inactive while request storage is still owned.

Each role dispatches its own callbacks. Direct streaming drivers can prepost several hardware descriptors and refill a completed slice without a software callback per packet. A successful DMA completion on one bus does not establish DMA accessibility or coherency on another.

## DMA ownership

The x86-64, i686 and Pi 4 builds use the same xHCI driver, [DMA page allocator](../../core/memory/dma_pages.h) and [channel lifecycle](../../core/dma.h). The host checks address width, cache policy and any active requester mapping when admitting a buffer. Controller-owned pages are admitted once. A stop request leaves storage pinned until the hardware confirms completion.

On Pi 4, xHCI uses the non-cacheable PCIe window. DWC2 uses the SoC bus alias. The [Pi DMA adapter](../../boot/pi/dma.h) handles direction-specific cache maintenance for cached buffers. A class driver never converts a CPU pointer into a bus address.

## Host class drivers

The [host adapter](host.h) is internal to the xHCI driver. The binding supplies a live slot. The shared binding selects the configuration once. A class driver can then select an alternate setting. Use ordinary USB endpoint addresses with the host API.

| Call | Purpose |
| --- | --- |
| `usb_host_path(slot)` | Read controller, root port, downstream route, speed and transaction translator. |
| `usb_host_control(slot, setup)` | Send a control request from an I/O task using the slot's shared control page. Respect the class driver's page layout. |
| `usb_host_open(slot, desc, available, alt)` | Add a USB 2.0 data pipe from an endpoint descriptor. The controller must accept the endpoint context and periodic bandwidth. |
| `usb_host_endpoint(slot, address)` | Look up a configured endpoint in that slot. |
| `usb_host_enqueue(slot, address, request)` | Queue a transfer on an exclusively owned pipe. |
| `usb_host_cancel(slot, address)` | Stop an active queued pipe from an I/O task. Returns follow confirmation of the stop. |
| `usb_host_close(slot, address)` | Drop an additional pipe after all its requests and callbacks return. |

Open, control, cancel and close may park the calling I/O task. Do not invoke them in a completion callback. The slot must remain live during use. The built-in streaming and bulk storage paths own their rings exclusively. Use a buffer from the host’s DMA32 allocation or its slot data page. A queued host request uses one data TRB and must fit inside one 64 KiB DMA window. Split larger operations at the class layer with the appropriate packet and protocol boundaries.

- [Hub](hub.h) status changes use the shared queue. Root ports use xHCI port events. The topology task handles power, debounce, reset, address zero and downstream removal. Descendants retire before their parent. A failed stop keeps the affected memory quarantined.
- [Storage](usb_bot.h) serializes Bulk-Only Transport command, data and status stages. A flash drive can take much longer than a periodic service interval.
- [Audio](iso.h) sizes DMA slices from the packet size in a page per direction. The completed TRB position identifies the slice. The current audio class supports a subset of 48 kHz USB Audio Class 1 PCM.
- [Input](input.h) and audio share a direct ring-to-slice lookup. Input keeps interrupt buffers posted. The controller schedules service according to the endpoint interval.

## Scope and qualification

The [device API](DEVICE.md) describes DWC2 limits, configuration trees and lifecycle. The Pi's separate DWC2 host path is a limited boot-input implementation. The general host path uses xHCI. Built-in host binding currently examines configuration zero and selects supported classes. The xHCI route representation permits five downstream hops and port numbers 1 through 15. High-speed hubs use a shared transaction translator setting. Full multi-TT, all composite combinations, hub power management, wider storage and audio class coverage and sustained periodic timing remain outside the verified scope.

Before claiming conformance, exercise USB Chapter 9 requests, class-specific behaviour, mixed-speed nested hubs, periodic bandwidth admission, simultaneous transfers, suspend and wake, removal under load and controller recovery. The [USB-IF compliance program](https://www.usb.org/usb2) also covers electrical behaviour and interoperability. A simulated register trace cannot establish either.
