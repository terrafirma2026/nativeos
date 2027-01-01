# USB transfer engine

The [USB 2.0 specification](https://www.usb.org/document-library/usb-20-specification) defines transfers, descriptors and bus behaviour. The [xHCI specification](https://www.intel.com/content/dam/www/public/us/en/documents/technical-specifications/extensible-host-controler-interface-usb-xhci.pdf) defines host rings, endpoint contexts and the controller's scheduling contract. Queue depth and callback budgets are NativeOS policy. This implementation is under development. It has no USB-IF compliance result.

The [host API](host/host.h) and [device API](device/device.h) share [transfer types](transfer.h) and [pipes](pipe.h). The [host engine](host/engine.h) handles wakeups, keyboard repeat, lock LEDs, pointer rates and shutdown for [xHCI](xhci) and [OHCI](ohci/ohci.h). Both controllers use the [same HID parser and protocol selection](classes/hid/bind_hid.h). [DWC2](device/dwc2.h) and [DWC3](dwc3/peripheral.h) share the [device engine](device/device_control.h). Built-in classes cover [HID](classes/hid), [audio](classes/audio) and [storage](classes/storage).

The [RK3588 handoff](dwc3/rk3588.h) checks power, clocks and PHY state. [DWC3 discovery](dwc3/discover.h) routes a powered host to xHCI and an idle peripheral to the device registry. Firmware selects the USB-C role before boot. In device mode, the [PHY interrupt](dwc3/rk3588_vbus.h) supports [cable changes](DEVICE.md#cable-changes) without polling. See [Orange Pi USB ports](../../boards/orange-pi-5-plus/README.md#usb-hosts) for requirements. The [installation test](../../boards/orange-pi-5-plus/install_test.py) moves a drive between hosts and checks that NativeOS finds its workspace after restart.

## Two independent roles

| Role | Controller | Where data goes |
| --- | --- | --- |
| Host | xHCI, including root and external hubs. [OHCI](ohci/ohci.h) for keyboards and mice on RK3588, directly or through full-speed hubs. [EHCI](ehci/ehci.h) for direct high-speed storage on RK3588 | IN receives from a peripheral. OUT sends to it. |
| Device | Pi 4 DWC2 and Orange Pi 5 Plus DWC3 on USB-C, including [isochronous streams](DEVICE.md#dwc3-isochronous-streams) | IN sends to the attached computer. OUT receives from it. |

Use [device controller discovery](DEVICE.md#discover-a-controller) to find ready peripheral ports on any target. An endpoint address belongs to one device on one bus. A hub routes traffic to the addressed child. It has its own control endpoint and interrupt IN status endpoint. EP0 stays with the owner of each bus. Host discovery does not connect the device port or select a device profile. Moving data between roles requires an explicit application and separate DMA ownership.

[USB 2 discovery](host/rk3588_usb2.h) checks each RK3588 controller pair together. EHCI uses interrupt-driven control and bulk transfers with two DMA pages per active host. It shares [mounts, filesystems and ejection](classes/storage/mass_storage.h) with xHCI. The current EHCI path supports one directly attached high-speed bulk-only drive per host, LUN 0 and 512-byte sectors.

OHCI uses a hardware periodic list and reports completions through interrupts. It shares the [configuration parser](host/config.h), [HID selection](classes/hid/bind_hid.h) and [input handling](classes/hid/input.h) with xHCI. The [hub class](classes/hub.h) decodes the same status bitmaps and change requests for both controllers. OHCI supports up to five external hub tiers, 15 ports per hub and 127 addresses per bus, subject to available bandwidth and memory. Two DMA pages cover the first 15 devices. The controller allocates seven more on demand when the tree outgrows that space. The general host pipe API below currently applies to xHCI.

## Transfers

[transfer.h](transfer.h) defines the wire types, USB 2 payload checks, the shared SuperSpeed companion decoder and caller-owned queues. Each endpoint direction has its own FIFO. Submission and detaching an entire stopped chain take constant time. There is no software queue depth limit. RAM, DMA addressing and the controller's physical ring or FIFO still constrain active transfers.

1. Zero-initialize a `UsbTransfer`. Set `data`, `bytes`, `done` and optionally `context`. Supply storage accessible to the selected controller.
2. Submit once. A successful submission hands the request and its buffer to that controller. The next request can start before the previous callback runs.
3. Wait for `done` before changing, reusing or freeing the request or buffer. The callback receives the actual byte count. A short receive can succeed. A failed head reports an error and the untouched tail returns cancelled.
4. Keep callbacks short. Ready endpoint queues rotate after each callback, with up to eight returns per foreground dispatch. Reset and removal may generate callbacks over many turns. The endpoint can be inactive while request storage is still owned.

Each role dispatches its own callbacks. Direct streaming drivers can prepost several hardware descriptors and refill a completed slice without a software callback per packet. A successful DMA completion on one bus does not establish DMA accessibility or coherency on another.

## One data pipe API

Host bindings supply a [UsbPipe](pipe.h) for each direction. A device function obtains one with `usb_device_pipe(port, address)` after configuration. Use the same submission code in either role.

```c
// The request must outlive the transfer. Use a separate slice for each active request.
static int start(const UsbPipe *pipe, UsbTransfer *r, unsigned bytes) {
    if (r->queued) return 0;
    r->data = pipe->data;
    r->bytes = bytes;
    return usb_pipe_submit(pipe, r);  // caller has set r->done
}
```

The default device slice holds one service payload. Use `usb_pipe_region(pipe, data, capacity)` for a larger DMA allocation. Submission checks the requested span and the controller checks its DMA and packet constraints. Call `usb_pipe_cancel(&pipe)` from a task that can park. Wait for all returns before releasing the storage. Discard borrowed pipes on detach or reconfiguration.

EP0 and enumeration belong to each role. The [host input adapter](classes/hid/host_input.h) and [isochronous adapter](xhci/iso.h) keep DMA slices posted for streaming. [HID report processing](classes/hid/input.h), [audio processing](classes/audio/audio.h) and [storage commands](classes/storage/usb_bot.h) use those host facilities without programming ring entries.

## DMA ownership

The x86-64, i686 and Pi 4 builds use the same xHCI driver, [DMA page allocator](../../core/memory/dma_pages.h) and [channel lifecycle](../../core/dma.h). The host checks address width, cache policy and any active requester mapping when admitting a buffer. Controller-owned pages are admitted once. A stop request leaves storage pinned until the hardware confirms completion.

On Pi 4, xHCI uses the non-cacheable PCIe window. DWC2 uses the SoC bus alias. The [Pi DMA adapter](../../boards/raspberry-pi-4/dma.h) handles direction-specific cache maintenance for cached buffers. A class driver never converts a CPU pointer into a bus address.

## Host class drivers

[Installable USB drivers for x86-64, i686 and Pi 4](../modules/README.md#match-a-usb-device) register an exact VID/PID. The [registry](class.h) schedules a match on registration and connection. The [host binding](host/class_host.h) submits one Configure Endpoint command per endpoint set. It publishes the set only on success and keeps DMA pages pinned if the controller fails to reply. Queued requests retain their storage until completion, including after an unload. The [configuration parser](host/config.h) checks every alternate before binding. It tracks endpoint ownership across interfaces and decodes SuperSpeed companion descriptors. Built-in drivers claim functions first. A module can use the remaining interfaces, with a shared control endpoint. Each endpoint direction owns a queue. Interrupt and isochronous requests post directly to the hardware ring so later service intervals can run before the first callback returns. Bulk reuses the shared FIFO. A failed periodic transfer fences the remaining DMA until the stop completes.

The [class adapter](class.h) keeps the first 53 request records in the binding page. Deeper queues add CPU-only pages. DMA allocations hold payloads in power-of-two sizes from 64 bytes through 64 KiB. Small transfers share a page. Each transfer fits one 64 KiB xHCI window. Completed buffers return to their size class for reuse.

The [host adapter](host/host.h) is internal to the xHCI driver. The binding supplies a live slot. The shared binding selects the configuration once. A class driver can then select an alternate setting. Use ordinary USB endpoint addresses with the host API.

| Call | Purpose |
| --- | --- |
| `usb_host_path(slot)` | Read controller, root port, downstream route, speed and transaction translator. |
| `usb_host_control(slot, setup)` | Send a control request from an I/O task using the slot's shared control page. Respect the class driver's page layout. |
| `usb_host_stage(slot, &add, desc, available, alt)` | Stage an endpoint in a private mask. Start with `add = 0`. If staging fails, call `usb_host_discard(slot, add)`. |
| `usb_host_commit(slot, add)` | Submit the staged set once. The host handles rejection or timeout. |
| `usb_host_pipe(slot, address, offset, bytes)` | Borrow a configured endpoint with a slice of the slot DMA page. |
| `usb_host_enqueue(slot, address, request)` | Queue a transfer on an exclusively owned pipe. |
| `usb_host_cancel(slot, address)` | Stop an active queued pipe from an I/O task. Returns follow confirmation of the stop. |
| `usb_host_drop(slot, mask)` | Remove a set of additional endpoints once their requests and callbacks return. |

The topology task serializes endpoint changes. Hold the slot lock across the whole change on a live slot. Commit, drop, control and cancel can park the task, so keep them out of completion callbacks. The slot must remain live during use. The built-in streaming and bulk storage paths own their rings exclusively. Use a buffer from the hostÃ¢â‚¬â„¢s DMA32 allocation or its slot data page. A queued host request uses one data TRB and must fit inside one 64 KiB DMA window. Split larger operations at the class layer with the appropriate packet and protocol boundaries.

The [event handler](xhci/controller.h) matches each transfer to its slot, endpoint and ring entry. A normal turn handles up to 32 events per controller. A request reaching its deadline gets one final check of up to one ring of queued events. The foreground and parked I/O paths share the same interrupt count and track unfinished work per controller.

- [Hubs](xhci/hub.h) report downstream resets through the interrupt status pipe. A single 200 ms deadline covers a missing reset notification. The topology task serializes address zero and retires children before the parent.
- [Storage](classes/storage/usb_bot.h) serializes Bulk-Only Transport command, data and status stages. A flash drive can take much longer than a periodic service interval.
- [Audio](xhci/iso.h) sizes DMA slices from the packet size in a page per direction. The completed TRB position identifies the slice. The current audio class supports a subset of 48 kHz USB Audio Class 1 PCM.
- [Input](classes/hid/input.h) and audio use the ring position to find the completed DMA slice. HID report IDs index the decoded layout directly. An empty card reader on a composite device leaves its input endpoints active.

## Scope and qualification

The [device API](DEVICE.md) describes DWC2 and DWC3 limits, configuration trees and lifecycle. The Pi's separate DWC2 host path is a limited boot-input implementation. The general host path uses xHCI. Built-in host binding currently examines configuration zero and selects supported classes. The xHCI route representation permits five downstream hops and port numbers 1 through 15. High-speed hubs use a shared transaction translator setting. Full multi-TT, all composite combinations, hub power management, wider storage and audio class coverage and sustained periodic timing remain outside the verified scope.

Before claiming conformance, exercise USB Chapter 9 requests, class-specific behaviour, mixed-speed nested hubs, periodic bandwidth admission, simultaneous transfers, suspend and wake, removal under load and controller recovery. The [USB-IF compliance program](https://www.usb.org/usb2) also covers electrical behaviour and interoperability. A simulated register trace cannot establish either.

## Exercising a mixed hub tree

The [topology test](../../tests/usb/topology_test.c) runs two companion trees with five hub tiers and 70 leaf devices. It injects downstream port changes and xHCI completions, including stale events. It checks every accepted request, branch isolation, inherited transaction translators and deepest-first retirement. The harness supplies stop acknowledgements and repopulates slots. The PC VM separately exercises enumeration, real guest commands and controller teardown.

The [transfer test](../../tests/usb/multiplex_test.c) covers interrupt, bulk, ISO, short controls, concurrent built-in input and module traffic, active unload and burst fields. The [descriptor test](../../tests/usb/hid_test.c) mutates every byte of sample configurations and HID reports. These tests do not cover electrical timing, every descriptor dialect or USB-IF certification. Extended SuperSpeedPlus isochronous companion descriptors, streams and configurations larger than 4096 bytes remain unsupported.
