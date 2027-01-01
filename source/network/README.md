# Native networking

The x86-64 and [Pi 4](../boards/raspberry-pi-4/README.md#wired-networking-and-workers) desktops share [one IPv4 stack](transport.c) on wired DHCP leases.
On x86-64, [SSH and SFTP](../services/console/README.md), the [Store](https/README.md)
and a running NX64 window share lwIP, its packet pool and the event engine.
SSH is optional. A new lease invalidates application handles. Closing a window
releases its sockets and cancels pending address resolution.

## Write a networked window

Include `<native.h>` then [`<network.h>`](../dev/tiny/include/network.h).
Call `native_network()` on the opening turn to subscribe. The host validates
the window first, then delivers `NW_NETWORK`. Call `native_network()` again on
each turn. A null result means the API is offline or the opening turn is still
being validated. Clear saved handles when offline and recreate them on reconnect.

Use `net->next(&flags)` once per event. A positive result is the socket handle.
Zero means there is no queued socket event, as on initial availability. Pending
events automatically schedule another turn. Ready bits coalesce and rotate
between sockets. Network callbacks never enter the app from the receive path.

| Operation | What to do next |
| --- | --- |
| `listen(port)` | On `NET_ACCEPT`, call `accept(listener, &peer)`. |
| `connect(ip, port)` | Wait for `NET_WRITE` before sending. |
| `read` and `write` | Use the returned byte count. After a partial write, keep the unsent suffix for `NET_WRITE`. Unread data schedules another `NET_READ`. |
| `bind(port)` | Creates a UDP endpoint. Call `receive` on `NET_READ`. |
| `send` | Send one UDP datagram of 1 to 1472 bytes. Use `0xffffffffu` for limited broadcast. Retry after `NET_WRITE` if waiting for ARP. |
| `close(id)` | Releases the handle. Drain pending reads on `NET_END`. Close on `NET_ERROR`. |

Use host-order numbers for IPv4 addresses and ports. Creation returns a positive
handle or a negative error. I/O returns zero when waiting and a negative value
on error or EOF. UDP receive returns -2 for an oversized datagram and -3 for
an empty one. Both consume the datagram. One datagram per UDP socket can wait
for the window. Further arrivals may be dropped.

One window can own up to 24 handles, including two listeners and four UDP
bindings. TCP 2222 and DHCP client UDP 68 are reserved. Buffers are shared,
so these limits do not guarantee capacity. Task Manager shows open TCP
connections, app listeners, UDP bindings and cumulative IPv4 bytes through
lwIP under **Services**. Ethernet frame counts are under **Events**.

## Optional example

Open [http.c](../dev/examples/http.c) in Notepad and run it as a TinyCC
x86-64 window. The source is also in the ISO's `TinyCC-source.tar.gz`.
The example listens on TCP 8080 while the window is open. Use it on an
isolated test network. It sends a fixed nine-byte body and closes each
connection. It has no authentication, file access or idle client timeout.

From `source`, run `unshare -n bash tests/network/apps.sh` to exercise
UDP echo, outbound TCP and 20 overlapping HTTP requests in a private TUN
namespace, both with and without SSH keys. The fixture tests the application
and stack together. The Ethernet route tests run separately in `check.sh`.
