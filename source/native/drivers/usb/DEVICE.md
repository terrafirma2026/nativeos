# USB device functions

Include [device.h](device.h) from built-in C code. Call `usb_device_port()` on the I/O foreground after controller discovery. A null result means no device controller is ready. The Pi 4 backend uses USB-C. The USB-A host stack runs independently.

## Register a function

1. Check the port's `caps`. Bits 1 through 15 of `in` and `out` indicate available endpoint numbers. Check `tx_fifos`, `fifo_words` and `max_control` too.
2. Build a `UsbDeviceProfile` with an assigned vendor and product ID in its 18-byte device descriptor. Supply `count` complete configuration trees in `full` and, for a high-speed port, `high`. Match configuration values and interface counts by array index. Keep the trees and callback context alive and immutable while connected.
3. Supply a dedicated DMA arena aligned to 64 bytes. Reserve the largest packet size for each endpoint address across all configurations and speeds, rounded up to 64 bytes per address. IN and OUT have separate buffers. On the Pi, use low RAM below 1 GiB. The port copies the profile structure and retains the pointers.
4. Call `port->configure(&profile)` while disconnected, then `port->connect(1)`. Both return one on success. The host selects the configuration. Only declared endpoints in the selected alternate settings open. Configuration zero closes them all.

For an example with two configurations, three interfaces and both directions of every transfer type, see [the simulated composite device](../../tests/usb/dwc2_test.c). The IDs there are test data.

## Transfer a packet

```c
#include "drivers/usb/device.h"
#include <string.h>

static int send_packet(UsbDevicePort *port, const void *src, unsigned size) {
    const UsbDeviceEndpoint *ep = port->endpoint(0x81);
    if (!ep || ep->busy || ep->halted || size > ep->size) return 0;
    if (size) memcpy(ep->data, src, size);
    return port->submit(0x81, size);
}
```

Call `submit(out_address, ep->size)` to arm a receive. On a successful submission the controller owns that buffer until completion, confirmed cancellation, reset or detach. Submit the next packet from the event callback. For a bulk stream, split the payload into packets and send a zero-length packet when the application protocol requires one. For isochronous traffic, the caller supplies each packet in time for its service interval. Delivery has no retry guarantee.

| Event | Key | Value |
| --- | --- | --- |
| `USB_DEV_CONFIG` | Configuration value | 0 |
| `USB_DEV_INTERFACE` | Interface number | Alternate setting |
| `USB_DEV_COMPLETE` | Endpoint address | Actual bytes |
| `USB_DEV_CANCELLED` | Endpoint address | 0 |
| `USB_DEV_HALT` | Endpoint address | Halted flag |
| `USB_DEV_SPEED` | 0 | High-speed flag |
| `USB_DEV_ERROR` | Endpoint address, or 0 for controller failure | 0 |
| `USB_DEV_RESET`, `USB_DEV_DETACH` | 0 | 0 |
| `USB_DEV_SUSPEND`, `USB_DEV_RESUME` | 0 | 0 |

Callbacks run in the foreground. Keep them short. Defer profile and connection changes until the callback returns. A reset or detach invalidates every active endpoint at once. Reacquire endpoint pointers after configuration or interface changes. A controller stop timeout withdraws the port. Keep the arena reserved on that fault until hardware reset.

Use `cancel(address)` to request an asynchronous stop. Wait for the event before reusing storage. Call `halt(address, 1)` or `halt(address, 0)` on an idle bulk or interrupt endpoint. Cancel outstanding packets before `connect(0)`. A busy disconnect returns zero. Remote wake requires configuration attribute bit 5, host permission and at least 5 ms of suspend. A successful `wake()` starts a timed pulse.

## Control transfers and limits

The shared engine answers standard requests. The profile's `control` callback supplies strings, class descriptors and class or vendor requests. For IN, write at most `capacity` bytes and return the count. For OUT, consume the complete payload and return zero. Return a negative value to stall. The scratch buffer is valid only inside the callback.

DWC2 currently supports EP0 at 64 bytes, up to 896 bytes of callback data, 16 interfaces, alternate settings 0–31 and one packet per endpoint direction in flight. Configuration descriptors stream directly from the supplied trees. Non-control IN endpoints require dedicated transmit FIFOs. High-bandwidth multi-transaction endpoints and USB 3 are outside this backend. Class protocols belong in the function using this API. The register tests simulate device mode. Physical enumeration, throughput and isochronous timing still need a Pi and an external host.
