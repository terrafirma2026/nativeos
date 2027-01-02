# USB device functions

## Discover a controller

Built-in C code uses the same [device API](device/device.h) on all targets. Call `usb_device_port()` on the I/O foreground to get the first ready controller. Walk additional ports with `usb_device_next(port)`. Discovery returns null on a host-only system. Check each port's capabilities and connection state before choosing one.

The [registry](device/registry.c) preserves discovery order. A ready controller can be disconnected, connected without a selected configuration, or actively configured by the external host. Cable removal resets the session and leaves the controller available. A failed controller leaves the registry. Both [Pi 4 DWC2](device/dwc2.h) and [Orange Pi 5 Plus DWC3](dwc3/peripheral.h) use this registry. USB-A uses the independent [host stack](README.md).

## External controllers and relay

The [external driver](external/controller.h) binds a vendor interface with the
`XUDC` signature. Version 1 negotiates the remote endpoint masks and transfer
types before publishing a port. The host path identifies the attachment. Two
controllers with the same product ID get independent ports and queues.
The upstream transport uses a bulk pair. The remote port accepts one full-speed
configuration (90 descriptor bytes), 64-byte packets and one outstanding transfer
per endpoint direction. The frame value is the last completion sample.

The optional final HELLO byte advertises `XU_CAP_CONTROL` for live EP0 requests
and `XU_CAP_ALT` for alternate settings. Check `port->reply`, `caps.fixed_config`
and the transfer type mask separately. A peer with the original ten-byte
response retains fixed bulk and interrupt support. ISO needs an advertised
ISO type and a streaming alternate. Drain that interface before switching.

The [relay](device/relay.h) takes borrowed pipes from the selected controller.
Use a zeroed `UsbRelay` for each route. Call `usb_relay_start` for one read
and forward, or `usb_relay_send` for a packet already in memory. Keep both
buffers exclusively leased through the completion callback. Repost from the
callback to continue, or cancel an active route with `usb_relay_cancel`.
Cancellation stops the endpoint, so give each route its own endpoint.
Keep the request and its buffers alive until the callback. Once the external
controller accepts cancellation, a crossing transfer reply cannot restart
the route. The cancellation reply or detach returns the request exactly once.
After detach or reconfiguration reacquire the pipes. The same API works with
DWC2, DWC3 and external ports.

### Endpoint mapping

[USB routes](routes.h) connect a dedicated host class to a configured
device port. The application chooses the source attachment and target port.
The host binding exposes only the endpoints it owns in the active alternate.
The target profile supplies its own identity, descriptors and control policy.

Each route group uses one source binding. Both layouts use the same API.

| Relay mode | Endpoint addresses |
| --- | --- |
| Direct forwarding | Keep the source addresses, for example `0x81` → `0x81`. |
| Endpoint mapping | Assign compatible target addresses, for example `0x83` → `0x81`. |

1. Register a dedicated `UsbClass` and pass its events to
   `usb_routes_host(&session, driver, event)`. Pass peripheral events to
   `usb_routes_device(&session, event)` before handling them in the app.
2. Once both sides are configured, call
   `usb_routes_match(binding, interface_number, port, routes, capacity)`
   with zeroed, persistent `UsbRoute` storage. Zero means no complete, unique
   match. To resolve ambiguity, supply explicit `source` and `target` addresses.
3. Call `usb_routes_start(&session, driver, port, routes, count)` on the I/O
   foreground. It checks the whole map before queuing. Each route moves one
   packet at a time. IN travels from the selected device to the remote host.
   OUT travels back. Completion schedules the next packet independently.
4. Call `usb_routes_stop(&session, USB_DEV_CANCELLED)` to end the session.
   Stop unregisters its dedicated class. Wait for `usb_routes_idle(&session)`
   before releasing storage or reconnecting. Disconnect the port separately
   if its other functions should also go away.

Both endpoints must agree on direction, transfer type and payload size.
ISO also requires matching service intervals. On controllers with queues,
repeat an ISO pair with a separate 64-byte aligned `iso_data` region and
`iso_bytes` capacity for each outstanding interval. The two buses have
independent clocks. The relay does not resample or replay missed intervals.
A reset, halt, configuration or alternate change ends the selection.
Register again and match the new live endpoints.

The profile's control callback can return
`usb_routes_control(&session, driver, port, *setup, data, capacity)` for a
selected descriptor read or class/vendor request. The source must already
be bound. EP0 works before configuration, but endpoint recipients require
an active map. The driver translates endpoint addresses, preserves interface
numbers and rejects requests exceeding the callback capacity. Addressing,
configuration and endpoint state stay local. The source completion answers
only the matching SETUP on the same port generation. No reply cache is used.

The [four-guest simulation](../../tests/usb/sim) binds a separate virtual
source to the test profile. The simulated S3 images are test fixtures only.

## Control-only enumeration

On Pi 4 and Orange Pi 5 Plus, firmware can set `/chosen/native,usb-identity` to two 32-bit device-tree cells containing an assigned USB vendor ID and product ID. With a ready peripheral controller this starts a vendor-specific interface with only endpoint zero. The external host can read its descriptors. The profile exposes no input or storage functions.

Leave the property absent to keep the port available for an application. Missing, truncated and out-of-range identities leave the port disconnected. The setting does not change the connector role or supply power.

## Add a controller driver

1. Keep one zero-initialized `UsbDevicePort` per controller. Fill its capabilities and callbacks. Each callback receives that port as its first argument. Supply `wake` if remote wakeup is advertised.
2. Call `usb_device_register(port)` once the device role is ready. Registration also works for control-only functions. A successful registration returns one.
3. Stop accepting submissions and call `usb_device_unregister(port)` before teardown or changing roles. Keep the port record alive while callers hold references. The driver still owns the DMA buffers until hardware confirms a stop.
4. Reacquire pipes after detach, reconfiguration or controller removal. A pipe from an earlier registration cannot submit or cancel work on a replacement.

The [registry test](../../tests/usb/device_registry_test.c) covers multiple controllers, removal and re-registration without board-specific defines.

## Register a function

1. Check the port's `caps`. Bits 1 through 15 of `in` and `out` indicate available endpoint numbers. Check `types & (1u << USB_PIPE_BULK)` for bulk support and the corresponding bit for interrupt or isochronous data. Check `tx_fifos`, `fifo_words` and `max_control` too.
2. Build a `UsbDeviceProfile` with an assigned vendor and product ID in its 18-byte device descriptor. Supply `count` complete configuration trees in `full` and, for a high-speed port, `high`. For SuperSpeed, add matching `super` trees with a six-byte companion descriptor immediately after each endpoint. Match configuration values and interface counts by array index. Controllers without `caps.super_speed` ignore these extra trees. Keep the trees and callback context alive and immutable while connected.
3. Supply a dedicated DMA arena aligned to 64 bytes. Reserve the largest service payload for each endpoint address across all configurations and speeds, rounded up to 64 bytes per address. Round OUT payloads up to a whole packet first. IN and OUT have separate buffers. Use low RAM below 1 GiB on Pi 4. On Orange Pi 5 Plus, allocate from the ARM DMA pool. The port copies the profile structure and retains the pointers.
4. Call `port->configure(port,&profile)` while disconnected, then `port->connect(port,1)`. A one means accepted. On DWC3, connection completes asynchronously. The host selects the configuration. Only declared endpoints in the selected alternate settings open. Configuration zero closes them all.

Selecting a configuration activates each interface's default alternate. A later `SET_INTERFACE` changes only that interface. DWC2 blocks new submissions on affected endpoints and holds the control status stage until their DMA and IN FIFO flushes finish. Other interfaces can continue to transfer. A new SETUP cancels the pending control change. Stops already requested still complete.

For an example with two configurations, three interfaces and both directions of every transfer type, see [the simulated composite device](../../tests/usb/dwc2_test.c). The IDs there are test data.

## Use the endpoint buffer

```c
#include "drivers/usb/device/device.h"
#include <string.h>

static int send_packet(UsbDevicePort *port, const void *src, unsigned size) {
    const UsbDeviceEndpoint *ep = port->endpoint(port,0x81);
    if (!ep || ep->busy || ep->halted || size > ep->size) return 0;
    if (size) memcpy(ep->data, src, size);
    return port->submit(port,0x81, size);
}
```

Call `submit(out_address, usb_device_capacity(ep, out_address))` to arm a receive. After a successful submission the controller owns the buffer until completion, confirmed cancellation, reset or detach. Use `ep->size` for a single packet and `ep->payload` for a full periodic service interval. The endpoint buffer also holds one bulk packet.

## Queue DMA transfers

Use `port->enqueue(port,address, &request)` for a stream. Each endpoint direction has its own FIFO of caller-owned requests. Queue depth depends on the memory the caller supplies. The driver schedules the next request on completion. It uses the supplied data buffer directly. The engine allocates no payload storage.

- Zero-initialize each `UsbTransfer`. Set `data`, `bytes`, `done` and optionally `context`. Use separate DMA-accessible buffers aligned and padded to 64-byte cache lines. Keep the request and its entire buffer unchanged until `done`. A zero return leaves the request with its current owner.
- A bulk request can span multiple packets up to the smaller of `caps.max_bytes` and `caps.max_packets * ep->size`. Queue a separate zero-byte IN request with a valid buffer when the protocol needs a terminating zero-length packet.
- OUT requests need positive whole-packet capacity. A short packet ends the request. The callback reports actual bytes. Each periodic request covers at most one service interval. For high-speed interrupt and isochronous endpoints the engine decodes up to three transactions per microframe from `wMaxPacketSize`. The default alternate setting cannot reserve isochronous bandwidth or interrupt payloads above 64 bytes.
- Use one submission method at a time on each endpoint. Queued requests receive completion through `done`. The profile event callback receives single-buffer completions and bus events. Cancellation, reset and detach return queued requests in order with `USB_DEV_CANCELLED`. On transfer failure the head receives `USB_DEV_ERROR` and remaining requests are cancelled. Wait for all cancellation callbacks to return before restarting that endpoint.

| Event | Key | Value |
| --- | --- | --- |
| `USB_DEV_CONFIG` | Configuration value | 0 |
| `USB_DEV_INTERFACE` | Interface number | Alternate setting |
| `USB_DEV_COMPLETE` | Endpoint address | Actual bytes |
| `USB_DEV_CANCELLED` | Endpoint address | 0 |
| `USB_DEV_HALT` | Endpoint address | Halted flag |
| `USB_DEV_SPEED` | 0 | 0 full speed, 1 high speed, 2 SuperSpeed |
| `USB_DEV_ERROR` | Endpoint address, or 0 for controller failure | 0 |
| `USB_DEV_RESET`, `USB_DEV_DETACH` | 0 | 0 |
| `USB_DEV_SUSPEND`, `USB_DEV_RESUME` | 0 | 0 |

Callbacks run in the foreground. Keep them short. Defer profile and connection changes until the callback returns. A reset or detach invalidates every active endpoint at once. Keep queued requests, callback contexts and data alive through their individual returns, which can span several turns. Reacquire endpoint pointers after configuration or interface changes. A controller stop timeout withdraws the port. Keep the arena reserved on that fault until hardware reset.

Use `cancel(address)` to request an asynchronous stop. Wait for the event before reusing storage. Call `halt(address, 1)` or `halt(address, 0)` on an idle bulk or interrupt endpoint. Cancel outstanding packets before `connect(0)`. DWC2 rejects a disconnect while DMA or callback returns are outstanding. DWC3 reports detach after hardware confirms the stop. Remote wake requires configuration attribute bit 5, host permission and at least 5 ms of suspend. On DWC2, `wake()` starts a timed pulse. DWC3 requests recovery from a suspended link and waits for a controller event to report resume.

## Control transfers and limits

The shared engine answers standard requests. The profile's `control` callback supplies strings, class descriptors and class or vendor requests. For IN, write at most `capacity` bytes and return the count. For OUT, consume the complete payload and return zero. Return `-1` to stall. On ports with `reply`, the route helper can return `USB_CONTROL_DEFER` while the host job is in flight. The scratch buffer is valid only inside the callback.

Optional `SET_DESCRIPTOR` writes are passed to the function. Accept only descriptors you support updating. For `SYNCH_FRAME`, return the two-byte little-endian frame where the active isochronous pattern began. The port's `frame()` reads the current 11-bit frame number. A function without implicit synchronization should stall this request. High-speed `TEST_MODE` starts only after successful completion of the IN status stage.

DWC2 currently supports EP0 at 64 bytes, up to 896 bytes of callback data, 16 interfaces, alternate settings 0–31 and one hardware DMA request per direction per endpoint. Configuration descriptors stream directly from the supplied trees. Non-control IN endpoints require dedicated transmit FIFOs. USB 3 requires a different backend. Class protocols belong in the function using this API.

The [register tests](../../tests/usb/dwc2_test.c) simulate both device mode and boot-keyboard host mode. They cover interrupted control transfers, concurrent stops and timer deadlines. Physical enumeration, throughput and isochronous timing still need a Pi and an external host.

[Orange Pi 5 Plus DWC3](dwc3/discover.h) requires a firmware-selected device role. When the PHY interrupt is unavailable, VBUS must be present at discovery and connection. It supports control, bulk, interrupt and isochronous transfers. EP0 uses 64 bytes at full and high speed and 512 bytes at SuperSpeed. Control payloads and configuration trees can each reach 2,048 bytes. It reserves one DMA page for events, transfer descriptors and control data.

### Cable changes

When `port->caps.reconnect` is set, a function can set `profile.reconnect = 1` before configuration. Then `connect(1)` can arm an unplugged port. Keep the profile, callbacks and DMA arena alive across cable changes. Call `connect(0)` to disarm. If hardware was active, wait for detach and all outstanding returns before releasing memory. The built-in control-only identity opts in automatically.

On RK3588 the [PHY driver](dwc3/rk3588_vbus.h) listens for both VBUS edges. A rapid replug waits for a confirmed controller halt and the last cancellation callback. A failed halt quarantines the DMA buffers. On both DWC2 and DWC3, reacquire pipes after a reset or detach even if the new endpoint has the same address and packet size.

### SuperSpeed

DWC3 offers 5 Gbit/s signalling when firmware leaves the SuperSpeed PHY active, the device tree allows it and the profile supplies `super`. The host and device share the [endpoint and companion decoder](transfer.h). The device engine generates the BOS and speed-specific device descriptors. Use `port->super` for the negotiated speed. A USB 2 connection selects the matching full- or high-speed tree.

Bulk and periodic endpoints can declare bursts of up to 16 packets. Isochronous endpoints can request up to three bursts per interval. For a 1,025-byte OUT interval with 1,024-byte packets, arm 2,048 bytes of DMA space. The driver reports an error if the host sends more than 1,025 bytes. Bulk stream IDs, U1/U2 entry and SuperSpeed function wake are unsupported. Remote wake applies to USB 2 only.

### DWC3 isochronous streams

Declare bandwidth on a nonzero alternate setting. DWC3 accepts `bInterval` from 1 to 14 and up to three transactions per high-speed interval. Use `caps.iso_transactions` and `caps.iso_interval` when set. Zero selects the general transaction count and the USB 2 interval limit, respectively. For OUT, reserve the whole receive capacity even when short packets are expected. For IN, queue the actual length.

An isochronous profile reserves one additional DMA page for all directions. Each direction can stage six requests from its queue. The controller starts on a host timing event and consumes one request per interval. Queue ahead to keep it running. If an interval is missed, the driver stops that direction before returning its buffers. Requeue after all callbacks arrive.

The [register model](../../tests/usb/dwc3_test.c) runs on the host and [in ARM64 QEMU](../../tests/usb/dwc3.sh). It covers all three speeds, concurrent streams, remote wake, reset and fault recovery. This tests the driver logic. It cannot establish physical throughput, frame accuracy or electrical behavior. Firmware selects the role at boot. Live role switching remains unsupported.
