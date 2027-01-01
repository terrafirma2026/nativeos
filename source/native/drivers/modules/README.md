# Installed PCI and USB drivers in C

Local USB drivers use the same C source and [NRD1 mailbox](../../dev/tiny/include/driver.h). The Console loads a snapshot from the workspace. A running instance keeps its own memory until it closes. Editing or deleting its file has no effect on the instance.

Drivers run with full hardware privileges on the foreground CPU. Each has its own allocation in the shared address space. Rebuild fixed-address drivers from source before loading them. Driver code has full kernel memory and hardware access. There is no user-mode transition, address-space sandbox or time slice. Driver files are unsigned, so use trusted local code only; a fault or bad loop in a driver can stop or corrupt the machine.

## Try it in a Live VM

1. Use QEMU with `-machine q35 -device edu`. Boot the unsigned preview using x86-64 UEFI, a graphical display and an xHCI keyboard. Select **NativeOS Live**.
2. Press **F3**, enter `driver example edu`, then choose **Run ÃƒÂ¢Ã¢â‚¬Â Ã¢â‚¬â„¢ Build .nx64...** in Notepad. Save as `/workspace/edu.nx64`.
3. Return to Console and enter `driver load /workspace/edu.nx64`. The result includes a slot number. The example takes over the EDU BAR0 directly, reads its identification and checks the virtual-card register. Enter `driver list` to see **Ready** and **BAR verified**.
4. Use `driver run 1` to run another check. Open **Devices** to inspect the driver name, generation and status. Substitute your own slot for 1.
5. Edit the sample, build a second file and enter `driver replace 1 /workspace/new.nx64` when the slot is ready. Use `driver unload 1` to stop the driver. Shutdown also detaches it.

For an AHCI controller, use `driver example sata`. For an Intel 8086:A2B1 or 8086:A131 thermal sensor, use `driver example pch`. Choose a different filename for each build. The Console is local. In Live mode use temporary loads.

## Install for subsequent boots

Only install trusted code. A driver runs with full hardware access on every matching boot and can halt startup. The checksum detects accidental corruption. It cannot authenticate the author or protect against someone with physical write access.

| Local Console command | Effect |
| --- | --- |
| `driver load /workspace/name.nx64` | Attach for this session. Test a new build this way first. |
| `driver install /workspace/name.nx64` | Bind a PCI function or register a USB match and save the driver on the installed volume. |
| `driver list` | Show active slots, installation IDs and inactive installations. |
| `driver unload 1` | Stop runtime slot 1. A saved installation remains available next boot. |
| `driver uninstall 1` | Remove installation ID 1 and detach its active instance. |

Use the installation ID for uninstall and the runtime slot for run, unload or temporary replacement. To change a saved build, uninstall it and install the new file. Editing the original leaves the saved copy unchanged.

The [driver engine](../engine.h) restores [saved copies](installed.h) after mounting the data volume. PCI installations require the saved address, device identity and revision. USB installations restore the VID/PID registration even when the device is unplugged. A waiting driver appears in `driver list`.


The volume's `/Drivers` directory is outside the exported workspace. For offline recovery, boot separate media and move the affected numbered `.NXD` file out of that directory on the NativeOS volume. Leave the EFI files intact.

## Match a USB device

Use `driver_bind(ND_USB, name)` and call `driver_match(vid, pid)` during identification. One registration matches one connected device at a time through xHCI. Built-in drivers claim their interfaces first. Associated interfaces stay together. A registration can use the remaining interfaces, including idle ones. EP0 is shared. On a mixed device, direct requests to an owned interface or active endpoint. Device-wide requests are unavailable there.

Build a freestanding C file with an `int main(void)` entry point and `#include <driver.h>`. From `source/native`, choose the target CPU.

```sh
bash drivers/modules/build-usb.sh x86_64  example.c example.nx64
bash drivers/modules/build-usb.sh i686    example.c example.nx32
bash drivers/modules/build-usb.sh aarch64 example.c example.nxaa
```

These builds use Clang, LLD and llvm-objcopy. Keep pointer initializers out of static data. The i686 and Pi 4 builds use position-independent code and support USB modules only. Use the corresponding filename with the same Console commands on each platform.

On `ND_ATTACH`, read the configuration descriptor tree from the first `ND_USB_DATA->config_bytes` bytes of `ND_SCRATCH`. Save the interface numbers, endpoint addresses, transfer types, packet sizes and intervals you need before scratch is reused. Call `driver_usb_interface(number)` during attachment to test ownership. Available interfaces start at alternate zero. Use `driver_usb_active(address)` to check which endpoints are open. The `in` and `out` fields are shortcuts for the lowest active address in each direction.

| SDK call | Behaviour |
| --- | --- |
| `driver_usb_queue(address, offset, bytes, tag)` | Submit bulk, interrupt or isochronous data. OUT reads from the scratch offset. IN data returns at scratch offset zero. |
| `driver_usb_control(type, request, value, index, length, tag)` | Send a class or vendor request or a standard IN request on EP0. OUT reads from scratch offset zero. Native owns standard bus state changes. |
| `driver_usb_alternate(iface, alt, tag)` | Select an alternate on an idle interface. Wait for success before using its new endpoints. Other interfaces may keep streaming. |
| `driver_usb_cancel(address, tag)` | Stop the addressed queue. Each outstanding transfer gets its own return. |

Each callback may request up to 16 data transfers and one serialized control, alternate or cancellation operation. Use 16-bit tags to correlate independent completions. A helper returning 1 means it recorded the request in the reply. The host processes the service operation first and then the data requests in order. A rejected request stops the batch and sets the driver status. Earlier accepted requests remain active.

Bulk requests can carry 65,536 bytes. Control requests can carry 65,535 bytes. Periodic endpoints are also limited by the service payload in their descriptor. For isochronous IN, submit the full service payload. Queue several requests before returning so xHCI can service consecutive intervals. Refill on completion.

On `ND_USB_DONE`, read `done_op`, `tag`, `completed` (endpoint address for data) and `result` (`ND_USB_OK`, `ND_USB_ERROR` or `ND_USB_CANCELLED`). For a successful IN, `driver_input()` gives the number of bytes in scratch. On `ND_DETACH`, discard outstanding tags and connection state. Unplugging keeps the registration available. Unload a temporary driver before replacing it.

The [USB adapter](usb.h) copies between scratch and attachment-owned DMA slices. Unloading revokes callbacks before releasing the module. The controller retains outstanding storage until it confirms a stop.

## Match another PCI function

Enter `driver example pci` for a [complete SMBus example](../../dev/examples/pci.c). Use `driver_bind(ND_PCI, name)` and declare a class and mask with `driver_pci_class(0x0c0500, 0xffff00)` or an exact ID with `driver_match(vendor, device)`. Optionally narrow the revision using `driver_pci_revision(first, last)`. The loader refuses empty selection rules, invalid masks, busy functions and devices reserved for built-in drivers.

On attach or request, `driver_pci_info()` gives the current command, status, subsystem ID where available, and capability flags. The module can interpret the snapshot in C. The host refreshes it from the matching device, validates its identity and checks ownership on every request. No change to Native.efi is needed for another reader of those fields.

Run `driver check` in Console or a provisioned SSH session. The diagnostic compiles only the bundled PCI, PCH and SATA readers. It skips missing or occupied devices and reports the PCI address, result and cleanup status. It accepts no path or source. Use `dma` to see the active core DMA channels.

## Request PCI interrupts

On x86-64, call `driver_pci_irq(modes, slots, status, mask)` after `driver_bind` during `ND_IDENTIFY`. Choose `ND_PCI` with an exact vendor and device match, or `ND_EDU`. The device needs an assigned memory BAR0 of 4 bytes to 4 GiB minus one byte. Passive readers can omit the request.

- For MSI alone use `driver_pci_irq(ND_IRQ_MSI, 0, 0, 0)`.
- For two MSI-X entries with MSI fallback use `driver_pci_irq(ND_IRQ_MSIX | ND_IRQ_MSI, 2, 0, 0)`. Entries start at zero and share one notification. Request 1 to 2048 entries for MSI-X and zero otherwise.
- Include `ND_IRQ_INTX` only if two distinct aligned 32-bit BAR0 registers expose cause and enable bitmaps. Supply their byte offsets as `status` and `mask`. Shared INTx requires a firmware route and direct DMA. Native declines this route under active DMA remapping. The handler tests the intersection and writes zero to the enable register before waking the driver.

For MSI or MSI-X, the DMA engine admits the first 4 KiB of `ND_SCRATCH` before attachment. Native enables bus mastering for the message route after the driver prepares the device. If admission fails, the load stops.

Keep causes disabled on `ND_ATTACH`. Save the BAR0 address from `driver_pci_info()` in driver state. Enable device causes on `ND_IRQ_READY`. On both `ND_IRQ_READY` and `ND_IRQ`, `driver_input()` gives the selected mode. An `ND_IRQ` can cover several completions. Check device status, acknowledge causes, drain ready work and restore the INTx enable mask when appropriate. Ignore notifications with no cause. Keep callbacks short.

Core 0 dispatches one ready driver per turn in rotation. Five interrupt drivers can be active together. Exhaustion or an unsupported route fails the load. Stop the source and drain transfers on `ND_DETACH`, including after a failed route setup. The loader releases the route on unload or shutdown and retains ownership for retry on failure. Unload before replacing an interrupt driver. See the [two-device QEMU test](../../tests/vm/modules.h).

## What can a module do?

The NRD1 mailbox is the loader protocol and a small host-adapter interface. It is not a privilege boundary: a ring-0 driver can access memory and hardware directly. Loading still requires the driver to answer `ND_IDENTIFY` and later events with a valid NRD1 reply. The host-mediated operations below are optional:

| Profile | Host input | Allowed request |
|---|---|---|
| ND_USB | Endpoint addresses and transfer limits | Queued bulk, interrupt and isochronous transfers, EP0 requests and alternate selection |
| ND_PCI | Standard configuration fields from an unoccupied PCI function | Read-only snapshot or an explicit IRQ request with BAR0 access |
| ND_EDU | PCI config address, BAR0 location and length, and the physical address of a 4 KiB scratch page | Driver owns the BAR directly; the host enables memory decode and restores the command on detach |
| ND_PCH | Raw reading from an enabled Intel sensor | Read only |
| ND_SATA | Implemented port mask of an active AHCI controller | Read only |

Call `driver_bind(profile, name)` on every event. During identification, optionally use `driver_match(vendor, device)` to narrow the profile to an exact PCI ID. Native chooses the first available matching PCI function by bus, device and function. Attach receives the device identity, revision, generation and bounded input. Return zero to accept, or a nonzero status to decline. Store persistent values in `driver_state[0..7]`. Use `driver_status(text)` for up to 64 printable characters.

An `ND_EDU` driver receives the physical address of its 4 KiB scratch page in `driver_pci_info()->dma_lo`/`dma_hi`; the same page is available as `ND_SCRATCH`. It can program the device's DMA engine or registers through BAR0 directly. The shared DMA engine admits that page before the address is published.

## Resource ownership

Each callback runs at CPL0 on core 0 and returns before the host reads its mailbox reply. The runtime does not preempt a callback. Keep callbacks short and return control to the foreground.

The host validates NRD1 replies and chooses which PCI function a profile may bind. For `ND_EDU` it enables PCI memory decode, then restores the original command on detach. The driver owns the BAR, registers and any DMA it programs. In Native-managed mode each device gets a separate DMA domain. The driver must drain transfers before detaching. See [DMA ownership](../../core/ENGINE.md). NRD1 keeps detach at event 4. Event 3 is retired. Drivers built with the interim event 3 header need rebuilding. Unload calls `ND_DETACH`, releases the driver's image pages and returns the device to the unowned list.

Drivers are unsigned and execute with kernel privilege. Native's built-in Ethernet, NVMe, graphics, audio, USB and wireless drivers keep ownership of their controllers; the loader refuses functions they own.

## Verification

On a physical OptiPlex 3050 running 21.4, the PCI reader identified the Intel A2A3 SMBus controller. The PCH reading and the two implemented SATA ports matched the built-in `sensors` and `sata` reports. Twelve consecutive checks left no drivers loaded. Free managed memory was unchanged.

Run `bash check.sh` in `source/native` to test compiler, validation, lifecycle, BAR handoff and page-table construction. After building the reference image, run `bash check-storage.sh` for a disposable QEMU test with two EDU devices, on-target compilation, direct BAR ownership, replacement, unload, shutdown and an AHCI reading.
