# TinyCC guest

The optional compiler is [TinyCC](https://bellard.org/tcc/) with a freestanding runtime. The build creates two RISC-V images, each with one target backend. The [host interpreter](rv.h) reads the selected compiler image as data. The RV64 backend compiles and runs the entire program inside guest RAM. The x86-64 backend emits a flat NX64 image for a separate processor execution step or explicit export. See [the Notepad examples](../README.md).

## Offline installation

The default EFI image carries a compressed copy of both compilers. On first use of a fresh workspace, [Store](../../packages/compiler.h) unpacks the pair, verifies the package against the image's SHA-256 digest and reads back the staged file before installing it at `/workspace/.native-apps/tinycc/compiler.pkg`. Each compilation reads only the selected compiler into temporary RAM and verifies its digest before execution.

In **Store → TinyCC**, press **Delete** to remove the workspace copy or **I** to reinstall from the EFI image. The empty `tinycc` directory preserves removal across restarts on a persistent workspace. Live sessions start fresh. See [Store commands](../../packages/README.md#manage-tinycc-offline) for Console and SSH.

**Upgrading from 21.13** — The compiler embeds the driver header. On a persistent workspace, select **Store → TinyCC** and press **I** once to install the 21.14 copy offline. Rebuild any driver compiled with the interim header that assigned event 3 to detach. The NRD1 detach event is 4.

## Build and test

Run from `source/native` on Linux or WSL with Bash, Python 3, Clang with the RISC-V target, LLD and llvm-objcopy. The compiler itself builds offline. The surrounding Native build uses the usual Native toolchain.

```sh
mkdir -p build
bash dev/tiny/build.sh build
bash dev/tiny/check.sh
NATIVE_TINYCC=1 bash build.sh
```

The first command after `mkdir` generates the raw package `build/tinycc.pkg` and the compressed copy and digests in `build/tiny.h`. It prints both sizes. The check builds each guest from source, executes examples and tests failed builds, out-of-range accesses, budget exhaustion and recovery. Use `NATIVE_TINYCC=0 bash build.sh` to omit the compiler, recovery copy and Store row.

## Execution boundary

* Each invocation receives 4 MiB of zeroed, temporary RAM. All guest registers contain guest values. Fetch, load, store and text extraction check the guest address range before accessing that RAM. RV64 programs can overwrite the compiler inside their own guest.
* A 16 million instruction budget covers compilation and any RV64 execution. The desktop offers other device work a turn every 4,096 guest instructions and every 64 KiB during memory clearing. Unsupported floating-point helpers stop the compiler. The guest allocator reclaims all storage together when Notepad releases it.
* The guest can report a short diagnostic, a short output line and a status. The x86-64 backend also returns a guest offset into an image descriptor. The host checks the full extent, magic, length and entry offset while the guest is stopped. It launches the resulting machine code as trusted ring-0 kernel code. The guest receives no host address, file handle or device access.

## NX64 output

[nxlink.h](nxlink.h) produces a relocatable image. The outer header contains the four bytes `NX64` and a little-endian entry offset with bit 31 set. This flags the new layout and causes earlier loaders to reject the file. The payload starts with `NXR1`, a 16-bit last text offset and a 16-bit initializer length. The text includes this header. The initialized data template follows the text, then a list of 16-bit payload offsets identifying 64-bit pointers. Relative references need no fixup.

The loader allocates a 64 KiB aligned block. Code, data and stack take 64 KiB each. Driver images have an extra 4 KiB scratch page between data and stack. Data initializers and pointer adjustments run once per load, so changes to globals persist across events. All instances share the same address space at CPL0.

The cross linker adds only the referenced memory and text helpers. The last 512 bytes of the writable mapping are reserved. The [window API](include/native.h) uses a mailbox 512 bytes below the end of data. The `puts` helper writes a null-terminated output line to the final 48 bytes. The host reads these fixed areas on return. Windows can opt into the [TCP and UDP API](../../network/README.md) for event-driven I/O. Socket calls use the buffers supplied by the caller. The code runs as trusted ring-0 kernel code through the [application runtime](../../apps/x64/runtime.h); faults and loops can stop the machine.

## Driver SDK

The x86-64 target also provides [`<driver.h>`](include/driver.h). Open Console with **F3** and type `driver example sata`. Choose **Run → Build .nx64...** in Notepad and save to `/workspace/Documents/Sata.nx64`. Back in Console, use `driver load /workspace/Documents/Sata.nx64`. The local driver loader selects compatible hardware. Use `driver list` for slot numbers, `driver run N` to request a new sample and `driver unload N` to detach. Installed drivers and applications execute in ring 0 as trusted kernel code with direct memory and hardware access; use only trusted examples.

Drivers and windows share the NX64 image format. The driver loader provides a 164-byte NRD1 mailbox at the same data offset in place of the window mailbox. The `NativePci` and `NativeUsb` extensions follow it. Existing NRD1 fields keep their offsets. The driver API is required for the identify and event handshake; inside a callback, ring-0 driver code can also access memory and hardware directly. The RV64 target has neither API.

Call `driver_bind(profile, name)` at the start of each turn, keep the identity stable and return zero from `main` for success. The name holds up to 24 printable ASCII characters. `driver_status(text)` publishes up to 64 characters. `driver_state[0]` through `driver_state[7]` provide eight unsigned words between turns.

| Event from `driver_event()` | Action |
| --- | --- |
| `ND_IDENTIFY` | Declare the profile and name. USB and interrupt-driven `ND_PCI` drivers need an exact `driver_match(vendor, device)`. Use `driver_pci_irq` to request a route. |
| `ND_ATTACH`, `ND_REQUEST` | Process the first or next sample and return. |
| `ND_IRQ_READY` | Enable device causes for the [selected PCI interrupt mode](../../drivers/modules/README.md#request-pci-interrupts). |
| `ND_IRQ` | Service pending causes on the foreground CPU. Notifications can coalesce. |
| `ND_USB_DONE` | Read the [USB result](../../drivers/modules/README.md#match-a-usb-device) and optionally request another transfer. |
| `ND_DETACH` | Stop using the device and return. |

For `ND_EDU`, `driver_pci_info()` also carries the PCI config address (`address`), BAR0 location and length (`bar_lo`, `bar_hi`, `bar_len`), and the physical address of a 4 KiB scratch page (`dma_lo`, `dma_hi`) that the driver accesses through `ND_SCRATCH`. The driver owns the BAR directly and can program the device registers and DMA engine itself.

The [PCI sample](../examples/pci.c) uses `driver_bind(ND_PCI, "PCI SMBus")` and `driver_pci_class(0x0c0500, 0xffff00)` to select an unclaimed SMBus controller regardless of its programming interface. Use `driver example pci` to open it. Change the class and mask or use `driver_match(vendor, device)` to select another function. At least one selector is required. Class and mask are 24-bit values with no class bits outside the mask. Optional `driver_pci_revision(first, last)` narrows the inclusive 0–255 revision range. The host combines every constraint during identification and reserves built-in devices for their existing owners.

On attach and request, use `driver_pci_vendor()`, `driver_pci_device()` and `driver_pci_rev()` for the matched identity. The read-only `driver_pci_info()` snapshot contains the command and status words. The `flags` field reports `ND_PCI_MSI`, `ND_PCI_MSIX` and `ND_PCI_SUBSYSTEM` when available. Only type-zero headers supply the subsystem pair, with subsystem vendor in the low 16 bits. The NRD1 PCI profile exposes no DMA, register-write or raw configuration request; a ring-0 driver can access those directly if it owns the hardware.

The [SATA sample](../examples/sata.c) counts implemented ports in the AHCI mask, including empty ports. The [PCH sample](../examples/pch.c) converts a supported chipset's raw temperature reading to degrees Celsius. The [EDU sample](../examples/edu.c) takes over the EDU BAR, verifies its identification and writes/reads its virtual-card register directly. The host tests execute the compiled examples against synthetic inputs.

## Source and license

`vendor/` contains the unmodified TinyCC sources and headers used by this build. They come from [Debian's original TinyCC 0.9.27 git snapshot](https://deb.debian.org/debian/pool/main/t/tcc/tcc_0.9.27+git20200814.62c30a4a.orig.tar.bz2), commit `62c30a4a`, dated 2020-08-14. The archive SHA-256 is `d63c113bcdd657f51c8ee197a0b0a24203603313e19a52b5f678d40ab7f5df35`, as recorded in the [Debian source description](https://deb.debian.org/debian/pool/main/t/tcc/tcc_0.9.27+git20200814.62c30a4a-2.dsc).

TinyCC is copyright Fabrice Bellard and contributors. The ELF and STABS definitions include work by the Free Software Foundation. Original notices are retained in the source files. This guest uses TinyCC under the [GNU Lesser General Public License, version 2.1](vendor/COPYING), without warranty. The added guest build files `config.h`, `runtime.h`, `guest.c`, `guest.ld`, `nxlink.h` and `build.sh` are supplied under LGPL-2.1-or-later. The guest and the host communicate through the guest instruction interface.

For a modified compiler, edit the guest sources and run the same commands above to rebuild and relink. Keep the notices, license and corresponding source, including the guest runtime and build scripts, available alongside distributed images.
