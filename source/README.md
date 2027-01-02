# NativeOS source map

[NativeOS.iso](boot/x86/multiboot/README.md) uses Limine on BIOS and UEFI. Its [Multiboot2 entry](boot/x86/multiboot/entry.S) starts the [i686 desktop](boot/x86/multiboot/live32.c) or the [x86-64 desktop](boot/x86/multiboot/live64.h). Both use the same [installed volume binding](boot/x86/multiboot/storage.h). The [PC media builder](media/debug/build.sh) packages both x86 Linux hosts. The [ARM host builder](boot/arm64/host.sh) packages the ARM64 tools with the same mode launcher and installer console.

Both PC targets compile the same [storage, USB, audio and network drivers](boot/x86/multiboot/README.md#shared-drivers). The [build script](drivers/build.sh) keeps their object files separate. The [driver engine](drivers/README.md) probes devices, connects drivers and reports ownership to [Device Manager](ui/adapters/hardware.h).

[Pi 4](boards/raspberry-pi-4/README.md) boots ARM64 from the same FAT partition as the PC UEFI loaders. It shares the desktop, timer queue, I/O tasks, xHCI and USB device binding with the PC builds. The [foreground adapter](ui/adapters/foreground.h) serves both ARM boards and i686. The [display profile store](ui/adapters/display_store.h) saves scale on installed systems. The Orange Pi and x86-64 drivers also support layouts across independent outputs. ARM64 uses its own board discovery and interrupt controller.

[Orange Pi 5 Plus](boards/orange-pi-5-plus/README.md) uses the same ARM64 desktop, allocator and xHCI engine. Its [board port](boards/orange-pi-5-plus/board.c) selects GICv3 and PSCI. Live and installed modes boot through existing U-Boot. Both ARM boards share the [workspace driver](boot/arm64/workspace.h). The [card driver](drivers/storage/sd/card.h) shares block transfers across [SDHCI](drivers/storage/sd/sdhci.h) on Pi 4 microSD and Orange Pi eMMC, and [DesignWare](drivers/storage/sd/dw_mmc.h) on Orange Pi microSD.

## Adding a built-in driver

For a USB device on xHCI, implement its interface once in [drivers/usb](drivers/usb). Parse descriptors in [config.h](drivers/usb/host/config.h), bind the selected interface in [driver_bind_usb](drivers/usb/host/bind.h) and handle removal in the shared xHCI path. Use the existing I/O tasks for waits. Test descriptor handling and detach under [tests/usb](tests/usb), then boot each applicable target. No CPU-specific USB registration is needed.

For a new controller, separate device logic from bus discovery, interrupt routing and DMA mapping. A PC discovers PCI functions. The [ARM64 runtime](boot/arm64/README.md) shares device tree decoding across board ports. See the [PCI device record](drivers/pci/device.h), [PC interrupt routing](drivers/usb/xhci/irq.h) and [Pi bridge](boards/raspberry-pi-4/io.h). A shared source file builds separately for each CPU. An x64 loadable package cannot run on ARM64 or i686.

## Installation and Debug

Limine starts Live and installed desktops directly. Install and Debug load Linux from the ISO. All three installer hosts run [the same installer](media/partition/install.py). The [Store client](network/https/README.md) downloads catalogue updates after handoff. The original Dell EFI build remains a hardware development target only.

The [media host](media/debug/init) loads shared Alpine tools plus the selected mode’s files. Debug follows the CPU width. [Install](media/partition/install.py) follows the bootloader width so it can use the firmware interfaces. Only Debug starts networking and QEMU. Install runs the [C partition planner](boot/disk/plan.h) through a [locked Linux disk adapter](media/partition/plan.c) and uses Linux tools for offline NTFS and ext4 shrinking, FAT32 creation and file verification. Limine handles the boot menu and exits UEFI boot services before starting the desktop.

## x64 startup

1. [Multiboot2](boot/x86/multiboot/live64.h) takes the framebuffer, memory map and modules from Limine. Only the [Dell development build](boot/x86/efi/entry.h) opens UEFI protocols and provides the console `boot` command.
2. [The desktop loop](native.c) paints the first desktop frame, starts storage, sets up the CPUs and enters the network loop.
3. [Driver startup](drivers/engine.h) brings up USB independently of [Ethernet link detection and DHCP](network/dhcp.h). With no supported NIC, the desktop and local USB service continue offline. With a NIC but no cable, Native waits for a link. Ethernet and Wi-Fi share [DHCP transitions](network/wire.h). Each holds its own address, route and retry deadline.
4. A matching ACK enables the IP services. The [network engine](network/README.md) serves applications and the Store independently of SSH. The [console](services/console/peers.h) supports one full session and a concurrent read-only SSH connection for `status`, `net`, `irq`, `help` and `exit`. Each connection authenticates separately. After a link loss, reconnect with the same key once the desktop shows an address and port again. Check the file after an interrupted transfer.

## Source map

| Directory | Responsibility |
| --- | --- |
| [boot](boot/README.md) | PC and Pi entry points, disk planning and standalone Dell EFI utilities |
| [platform](platform) | ACPI, IOMMU, reset and board policy. Check [optiplex.h](platform/optiplex.h) before changing disk or power settings. |
| [core](core) | [Memory allocation, caching and copies](core/memory), [CPU workers](core/cpu), interrupt delivery and timer deadlines |
| [inference](inference/README.md) | [Load and reuse INT8 models](inference/README.md#load-a-model) from Console, SSH or the [C API](sdk/inference.h). Dense, convolution, depthwise and pooling use portable C or AVX2. |
| [drivers](drivers/README.md) | [PCI discovery](drivers/pci), [storage](drivers/storage), [network adapters](drivers/network), [USB](drivers/usb), [audio](drivers/audio) and [board peripherals](drivers/board) |
| [GPU](drivers/gpu/README.md) | Skylake connector sensing, DisplayPort timing trials, QEMU Standard VGA modes, desktop layout and pointer routing |
| [display](display) | Shared graphics output, font rasterization, scene recording and strip composition |
| [network](network) | Ethernet, ARP, ICMP, DHCP, [TCP and UDP](network/README.md), DNS and HTTPS |
| [services](services) | C board and console interfaces, [hardware and benchmark reports](services/reports), [C command dispatch](services/console/commands.c) and [SFTP](services/console/files.c), [SSH sessions](services/console) on x86-64 |
| [filesystem](filesystem) | Volume access and filesystem adapters, including FatFs and NTFS-3G |
| [ui](ui) | Desktop, applications, shared controls and [adapters for live hardware data](ui/adapters) |
| [sdk](sdk/README.md) | C app and driver contracts, examples, host models and development stages |
| [apps](apps) | [Local applications](apps/README.md), [x86-64 execution](apps/x64/README.md), core 0 event dispatch and the Elapsed loader |
| [packages](packages/README.md) | Signed offline catalogue, Store actions, update receipts, recovery and release tools |
| [dev](dev/README.md) | Notepad C subset and the isolated TinyCC guest |
| [media](media/README.md) | Hybrid ISO build, Live mode and disposable installation checks |
| [tests](tests) | Host tests and fixtures by subsystem, plus [VM checks](tests/vm) |

[check.sh](check.sh) discovers subsystem tests in `tests/*/*_test.c` outside `tests/vm` and runs the [SDK checks](sdk/check.sh). Keep test filenames unique. [check-storage.sh](check-storage.sh) runs the VM and volume tests separately.

### Window and command routing

Register each window once in [apps.h](ui/apps/apps.h). Its [WindowView](ui/windows/view.h) holds the title, color, initial bounds, body renderer and optional handlers. The [frame](ui/windows/frame.h) draws the title, [menu bar](ui/controls/menubar.h) and optional [navigation pane](ui/controls/navigation.h) before calling the body. Launchers and SSH requests use [nav_open](ui/windows/navigation.h).

A window can supply a fixed menu or choose one for the current folder. Each [popup](ui/desktop/menu.h) binds its rows to named commands when it opens. Files uses the same command handler for the [context menu](ui/apps/files/context.h), menu bar, toolbar and keyboard. The [layout tests](tests/ui/layout_test.c) exercise all four paths. A modal dialog receives primary clicks and prevents gestures from reaching controls behind it. The close handler can defer closing until the user resolves unsaved changes.

The boot processor owns packet processing and display updates. Device interrupts and one-shot timer deadlines trigger service. Link changes invalidate the old lease and session. Native reads the NIC's own MAC from hardware. The workstation authenticates with its Ed25519 key and can change adapters without updating the Dell.

### Native event engine

The [execution design](core/ENGINE.md) defines ownership, work limits, wakeups and the shared wait path for post-boot drivers.

[Core 0](core/timers/clock.h) keeps the Native interrupt table active after verifying the local timer. [Device vectors](core/interrupts/vectors.h) use APIC priority class E and the local timer uses class F. The [assembly handlers](core/interrupts/irq.S) allow a timer to preempt a device handler before its end-of-interrupt acknowledgement. Their only application state is counters and a pending-work flag. Drivers retain ownership of their rings. In the Dell development build, core 0 keeps this interrupt table and the caller's interrupt state during [UEFI runtime calls](https://uefi.org/specs/UEFI/2.11/02_Overview.html#x64-platforms). A service may temporarily mask interrupts. Native restores the incoming interrupt flag on return.

The [VM harness](tests/vm/boot.h) reads the live OVMF boot order and then injects a slow variable service. It checks that a timer can interrupt the Ethernet handler during this service, the caller's interrupt flag is restored on return and pending work prevents an idle wait. Only the instrumented VM handler extends the test window. The VM has no physical Realtek controller.

The SSH commands `jitter` and `limits` return to the executor between observations. An absolute 100 Âµs schedule skips missed periods. The [sample window](core/timers/sample.h) tracks deadlines and the [percentile calculation](core/timers/gap.h) keeps full-width TSC differences. Clock requests and worker jobs publish once and return on acknowledgement or timeout. RAM benchmarks service the desktop and network between timed batches.

The [engine](core/engine.h) uses two 64-bit values per pass, the current timestamp and the time until the next deadline. The [dispatcher](core/dispatch.h) combines the earliest queued timer with USB, audio, Wi-Fi, DHCP, TCP and lease deadlines on core 0. Each worker has a local timer and uses the same [queue implementation](core/timers/queue.h). C and assembly share the [worker page layout](core/cpu/page.h). A turn takes up to eight due timers. Remaining due work keeps the CPU runnable.

Core 0 stays awake between events. It executes `PAUSE` and checks volatile interrupt latches until a one-shot timer or device interrupt signals work. This wait never polls device registers or rings. The `irq` report and load charts count it as logical idle time. The active clock and RAPL package power readings include it. The `irq latency` command measures timer interrupt entry to foreground resumption during this wait. Compare `irq callback` (foreground) and `irq direct` (interrupt eligible) for deadline lateness and the time from the timer IRQ timestamp to callback entry.

#### Scheduling a one-shot

Use the [timer API](core/timers/timer.h) from the boot CPU's foreground. Give each independent request a persistent, zero-initialized timer. The [chart and status callbacks](ui/adapters/telemetry.h) are live examples.

```c
static uint64_t last_lateness;
static void on_sample(NativeTimer *self,uint64_t late_ticks){
    (void)self;
    last_lateness=late_ticks;
}
static NativeTimer sample={.fire=on_sample};
static int request_sample(void){
    return timer_after_ns(10,&sample);
}
```

- Use `timer_at_ticks(absolute_tsc,&sample)` for an absolute deadline. Relative calls are `timer_after_ticks`, `timer_after_ns`, `timer_after_us`, `timer_after_ms` and `timer_after_seconds`. Each returns 1 on success. Rescheduling replaces the previous request. `timer_cancel(&sample)` returns 1 if it removed pending work.
- For a single shared wake without a callback, use `wake_at_ticks`, `wake_in_ticks`, `wake_in_ns`, `wake_in_us`, `wake_in_ms` or `wake_in_seconds`. The latest request replaces that wake. `wake_cancel()` clears it. SSH commands have a separate timer.
- Relative times [round up](core/timers/units.h) to whole TSC ticks. Zero and overdue requests run on the next foreground dispatch. The signed comparison window is less than half the 64-bit counter range. A rejected interval leaves the existing timer intact.
- On x86-64 each queue uses 56 bytes and each timer uses 56 bytes. The [alarm cache](core/timers/alarm.h) uses another 16 bytes. There is no heap allocation. Insertion can walk the list. Unlinking takes constant time. Checking the earliest deadline takes constant time.
- Deferred callbacks run in the foreground and can reschedule themselves or cancel a peer. For a short integer-only signal, use [direct delivery](core/ENGINE.md#direct-timer-callbacks) with `TIMER_IRQ_FN` and `.mode=TIMER_DIRECT`. The IRQ may preempt foreground code. Keep the timer alive until foreground retirement or cancellation. Only the foreground may change the queue.

The initial TSC probe can defer work if it observes an older timestamp. Ordered reads anchor relative requests, measure deferred lateness just before each callback and check the deadline after programming the hardware. An unchanged deadline reuses the existing alarm until a timer interrupt invalidates it. If the deadline is already due, Native skips the wait. The SSH `irq` report gives the worker reply interrupt count, core 0 callback count and last and worst dispatch lateness in TSC ticks and nanoseconds. These include any foreground delay. The requested unit does not guarantee response time.

See the [queue tests](tests/timers/timer_test.c), [register access tests](tests/timers/alarm_test.c) and [VM checks](tests/vm/boot.h) for rounding, cancellation, rearming, counter wraparound and unrelated device interrupts.

#### Device waits

A scheduled operation saves its state and returns. A later pass checks it when its deadline arrives or its device signals completion. An early wake alone cannot complete the operation. The [engine tests](tests/timers/deadlines_test.c) cover independent probes, cancellation, wraparound and completion at the deadline.

Native 20.24 runs storage startup and local file actions on a reusable 128 KiB stack. The primary [SSH and SFTP session](services/console/channel.h) gets a separate 128 KiB stack on first use. [Pending work](core/ENGINE.md#independent-device-work) can yield at an I/O request and resume after its interrupt, timeout or lock handoff. CPU selection stays explicit.

[NVMe](drivers/storage/nvme/controller.h) can overlap two workspace reads. Each group submits up to four 4 KiB pages with one doorbell. The two groups use 32 KiB of data pages in total. The [shared DMA engine](core/ENGINE.md#one-dma-engine-across-the-system) protects buffers until retirement. A failed completion can quarantine a group. Writes and EFI access wait in order for exclusive use.

Run `dma` locally or over SSH for NVMe assignments and a live count of active and draining system channels. All built-in DMA drivers use the [same channel API](core/dma.h). The queue owner runs it locally. Core 0 keeps system drivers and ordered writes. Explicit worker selection applies to workspace reads. Each worker can service more than one independently bound hardware queue.

The [filesystem](filesystem/ownership.h) serializes changes per volume. Clean, read-only workspace files can use separate FAT windows. The desktop, radio and console have independent handles. The NTFS allocator and each volume's file cursor stay protected. Media replacement invalidates queued requests. Notepad holds the workspace through its final conflict check and rename. SFTP yields between 32 KiB chunks and during long directory scans.

Each xHCI controller has a 32 KiB stack for startup and topology changes. Storage commands preserve their command, data and status order per device. Wi-Fi firmware reads, verification, radio commands, audio setup and stream retirement use resumable tasks. Wi-Fi and audio retirement each allocate 32 KiB on first use. A separate 32 KiB [foreground bridge](core/reactor.h) remains available for final drain and shutdown. Individual UEFI runtime calls are synchronous.

Files caches eight page positions and checks the mount, directory and revision before reuse. FAT and exFAT metadata scans periodically service timers and transport. NTFS timestamps, the desktop and `rtc` share one firmware time sample taken at boot. They advance it by elapsed TSC ticks. The clock can drift and `rtc` reports unavailable if the boot sample was invalid.

The `io test` and `check /usb` commands return to the SSH executor between read pairs and audit batches. Dropping a pending command releases its timer or audit memory. Removal invalidates a pending audit even if the same path is reused. The `irq` report identifies which timer callback set the highest lateness record.

The [VM test](tests/vm/boot.h) checks timer delivery before mounting storage, stack lifetime and timeout. It holds NVMe reads while USB audio streams and while a keyboard opens and closes Start. The isolated SSH and SFTP harnesses exercise the production stack switch with received data and batches of directory entries.

[Clock setup](core/timers/clock.h) verifies timer interrupt delivery before storage startup. Core 0 uses the same active wait for worker startup signals and acknowledgement deadlines.

### Hardware inventory and power

Device Manager, Settings, Task Manager and the local Console share a [connection index](platform/topology.h). The boot scan records PCI bridge and ARM board links. USB changes rebuild port links on demand. Driver status and IRQ information come from live records in memory. The [tree control](ui/controls/tree.h) keeps expansion and selection by controller, root port and hub route across USB slot reuse.

Type `devices` in the local Console to see eight entries at a time. In `#7 <- #6`, device 6 is the parent of device 7. Use `devices 9` for the next page. Numbers can change after hot-plug. A USB device uses its host controller for interrupts and DMA. DMA32 or DMA64 reports the xHCI controller's address capability, independent of the current buffer allocation.

The index covers up to 128 PCI or board records and 255 USB devices. PCI enumeration is fixed at boot. Memory data uses [SMBIOS Type 17](https://www.dmtf.org/sites/default/files/standards/documents/DSP0134_3.7.0.pdf#page=99) with a limit of 16 populated modules. Incomplete capacity information is displayed as unknown. Slots with no module are omitted.

Restart and shutdown share one [power task](core/clients.h). The first request wins. The engine waits up to ten seconds for device owners to drain and refuses an open file or unretired DMA. USB storage flushes on the idle desktop stack. A failed eject cancels the request before hardware teardown. Any disks already ejected stay ejected. During this step the SSH executor pauses new commands while TCP and device completions continue.

All xHCI controllers share a single one-second halt deadline. A controller that fails to halt keeps its DMA pages reserved. Native waits up to five seconds for NVMe shutdown acknowledgement. If that fails after teardown, the system remains offline and requires a manual power cycle. After the task releases the desktop stack, core 0 issues the [platform request](platform/reset.h) once. An ACPI reset that returns arms a 500 ms one-shot failure timer. Another timer can run during this interval. UEFI shutdown is terminal. An unexpected return leaves storage offline and displays an error.

Boot-variable operations yield between firmware calls, including when no private command stack is available. A verified change returns just the affected value or its absence. A full inventory requires an explicit request. Native cannot suspend a running firmware service or guarantee the time taken by a hardware reset.

### USB controllers and devices

Core 0 schedules USB attachment on the existing one-shot timer. Root ports debounce for 100 ms. A reset completion event starts 20 ms of recovery, with a one-second timeout if the event is lost. Each controller reserves address zero for one root or downstream port at a time. After addressing, the device waits 5 ms before descriptor reads. Storage devices settle for 50 ms and get at most eight readiness attempts, 100 ms apart. The [drive probe test](tests/usb/storage_probe_test.c) checks the retry limit, delayed success, absent media and unplug. A disconnect cancels pending probes before releasing the slot.

The [controller code](drivers/usb/xhci/controller.h) starts each host and owns its command and event rings. The [endpoint helpers](drivers/usb/xhci/endpoints.h) build control transfers and endpoint contexts for [HID](drivers/usb/classes/hid/bind_hid.h), [hubs](drivers/usb/xhci/hub.h), [storage](drivers/usb/classes/storage/mass_storage.h) and [audio](drivers/usb/classes/audio/audio.h). Each driver configures its own interfaces. The [endpoint tests](tests/usb/endpoint_test.c) cover both context sizes, keyboard LEDs and independent playback and capture endpoints.

The [xHCI driver](drivers/usb/xhci/xhci.h) allocates a host record for each segment 0 xHCI PCI function discovered at boot. The existing PCI inventory holds 128 functions across all device classes. Each host has independent command and event rings, deadlines, address-zero arbitration, and root and slot tables sized from its HCSPARAMS1 register. Every device points to its owning host, so identical slot IDs and port paths on different controllers stay distinct. Each host requires interrupts. PCs use MSI-X, MSI or [shared INTx](core/ENGINE.md#pci-interrupt-routing) where supported. Pi 4 uses its PCIe interrupt line. Core 0 checks event rings on notification and continues any unfinished batch. A controller that cannot complete startup with interrupts stays offline while the others continue. Device records live in the unused part of each attached device's context page. The [hub driver](drivers/usb/xhci/hub.h) reads each hub's descriptor, debounces its ports, and serializes resets while a device uses address zero. The [route helpers](drivers/usb/host/route.h) keep the root port separate from up to five downstream hops, each numbered 1 through 15. High-speed hubs use the default single transaction translator. Removing a hub retires its descendants first. A failed Disable Slot quarantines the device's DMA pages. The eight USB filesystem mount names are independent of slot allocation.

Run `bash check.sh` for input, tree, memory decoding and power confirmation tests. The storage VM test also verifies live USB changes in Device Manager. After building, run `python3 media/check.py build/NativeOS.iso --power-only` with QEMU and OVMF to exercise both Windows keys and guest shutdown using an isolated temporary disk. The script boots the production image without any network or host disks attached.

## Memory policy

On the Dell, [cache initialization](core/memory/cache.h) checks the boot processor's existing identity mappings above 1 MiB. It combines PAT entries with variable MTRRs at each mapping and range boundary using [Intel's memory type rules](https://cdrdv2-public.intel.com/825743/325462-sdm-vol-1-2abcd-3abcd-4.pdf#page=3438). The post-handoff allocator admits writable WB conventional pages. Driver checks require UC mappings for the checked register ranges. Unsupported CPU configurations keep the firmware policy and report it as unverified. Native leaves MTRRs and the original firmware page tables intact.

For the supported Intel graphics aperture, [display setup](boot/x86/display_cache.h) checks the entire page-aligned GOP surface and rejects aliases. It builds private copies of only the affected page tables, splitting large pages to give the framebuffer WC while preserving neighbors and permissions. It selects an existing WC PAT entry or an unused duplicate and verifies the new entry. The mapping switches after firmware handoff and before starting the workers. Each secondary processor sets and checks the same PAT before running jobs. If the checks fail before the switch, the existing mapping stays active. The `mem` command reports the effective types.

The [line allocator](core/memory/lines.h) gives controller-lifetime USB tables separate 64-byte spans in one DMA32 page. Large scratchpad arrays can use a separate page. Event rings and per-device allocations retain page granularity. Each secondary processor publishes a single aligned 64-byte reply. The FIR history occupies a separate private line.

## Dependent read latency

Run `mem latency` over SSH. This is an on-demand core 0 test. Every 2,048 timed loads the benchmark checks whether desktop and network service are due. The time spent servicing them is excluded from the average. Cache disturbance and timestamp overhead can still change the result. It uses 32 MiB of temporary write-back memory and releases it before returning. No addresses or test sizes are accepted from the client.

[The benchmark](core/memory/latency.h) links one pointer per 64-byte line in a shuffled cycle. For each power of two from 16 KiB to 32 MiB it warms one complete lap. It then measures eight consecutive batches using fenced TSC reads and the boot-calibrated timer frequency. Each batch contains at least 16,384 dependent loads. The three values are the minimum, median and maximum of eight **batch averages** in ns per load. Loop and timestamp overhead are included. The timer is separate from the active CPU clock.

The [report](services/reports/latency.h) lists data and unified cache capacities from [CPUID leaf 4](https://cdrdv2-public.intel.com/821612/248966-Optimization-Reference-Manual-V1-050.pdf#page=354). Working sets probe the hierarchy indirectly. The timings include any hits in other levels and address translation overhead. For a comparison, repeat with the same desktop and CPU settings, first with idle workers and then with workers running a defined workload.

## Sound

[Sound routing](drivers/audio/router.h) dispatches the selected input and output independently. Both backends share the [PCM generator and peak meter](drivers/audio/pcm.h), Sound controls and console inventory. The list holds 32 ports per direction. Leaving Sound stops capture. Removing a selected microphone mutes the input before any replacement can be used.

### USB audio

The [configuration walker](drivers/usb/host/config.h) checks each interface and alternate setting once. The [USB Audio Class 1 parser](drivers/usb/classes/audio/audio_format.h) selects an independently switchable Type I PCM alternate with 48 kHz in its discrete list or continuous range. Full-speed and high-speed endpoints must have a 1 ms interval, 16-bit mono or stereo frames and a maximum packet size of 256 bytes or less. Output supports adaptive and synchronous sinks. Input supports asynchronous and synchronous sources. Feedback-dependent modes and other class versions are skipped. On a composite headset the audio binding takes priority over HID buttons.

The [isochronous transport](drivers/usb/xhci/iso.h) allocates a transfer ring and a 4 KiB data page on first use per direction. The [USB stream code](drivers/usb/classes/audio/audio.h) generates each preview packet directly in a DMA slice and meters completed input packets in place. Sixteen service intervals can be outstanding. A stop drops the endpoint and returns the interface to alternate zero. The pages are reused for subsequent previews and released after Disable Slot on unplug. Errors leave unconfirmed DMA memory pinned.

[Host tests](tests/audio/usb_audio_test.c) exercise descriptors, short input packets, ring wrap, metering and disconnect. The VM checks repeated output and active removal using QEMU's USB audio device and a WAV sink separate from HDA.

### HD Audio

The [HD Audio driver](drivers/audio/hda.h) starts on first use. It queries the codec through the immediate command interface while CORB and RIRB are stopped. The [route builder](drivers/audio/codec.h) traces analog pin connections to DACs and ADCs with explicit bounds on depth and work. The UI operates on channel state, with separate input and output selection and mute. `audio pins` reports the discovered graph. The [Dell ALC255 combo-jack wiring](https://github.com/torvalds/linux/blob/v6.12/sound/pci/hda/patch_realtek.c#L11361-L11364) is recognized only for subsystem 07a3:1028 and the corresponding pin map. The two modes share a physical jack. Use Headset mic for CTIA and Mic jack for a microphone-only plug. The [codec test](tests/audio/codec_test.c) checks the mixer selectors, cycle handling and preview levels.

The [stream engine](drivers/audio/stream.h) allocates 14 DMA32 pages shared across previews and microphone metering. The preview uses 8,192 stereo frames at 48 kHz with a silent tail. The input alternates between two 8 KiB buffers. Stream interrupts wake the event loop. Playback can schedule one final check for samples still in the FIFO. Idle audio has no scheduled work. The VM starts with memory decode disabled and checks that playback interrupts arrive, mute prevents playback and a microphone buffer completes before shutdown.

## Intel 8265

The [PCIe driver](drivers/network/wifi/iwl8265.h) targets 8086:24fd. It uses a 256-entry receive ring, transmit descriptor rings, a status area and a 128 KiB staging buffer for the [Intel firmware](https://wireless.docs.kernel.org/en/latest/en/users/drivers/iwlwifi/core_release.html). The firmware is distributed separately. Set `IWL_IMAGE` to its absolute path for the optional [parser test](tests/wifi/iwl_test.c). The driver starts the API 36 INIT image and uses the device calibration records for the separate runtime image. It stops bus mastering before returning pages to the allocator and retains the pages if the adapter does not acknowledge a stop.

The implementation follows the [8000-family configuration](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/cfg/8000.c), [PCIe startup and service DMA](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/pcie/trans.c), [legacy FH receive path](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/pcie/rx.c) and [firmware notifications](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/fw.c). The radio stays offline after the test. A completed service transfer only proves the adapter fetched the data. The driver separately waits for the INIT ALIVE notification. A simulated [register fixture](tests/wifi/iwl_transport_test.c) exercises the ownership, queue and transfer helpers without starting a radio.

After ALIVE the [command driver](drivers/network/wifi/commands.h) compares the scheduler base reported by the firmware against the device register. It initializes queue 0 on FIFO 7 and requests the first 2 KiB of the software, PHY SKU and regulatory sections through the [NVM cache API](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/nvm.c#L72-L143). Each read has its own mapped descriptor and a bounded deadline. A short response must include the required fields. The channel counts are diagnostic and confer no permission to transmit.

The driver intersects the firmware and hardware antenna masks before sending PHY configuration. INIT notifications contain device-specific calibration data. The driver keeps the records in RAM across the adapter reset and requires INIT_COMPLETE and all four calibration types before starting the [runtime phase](drivers/network/wifi/runtime.h). The runtime has its own ALIVE notification. It requires a paging layout, antenna settings, calibration records and PHY configuration. Commands have a bounded reply wait and reuse staging pages only after completion. The test stops the adapter afterwards, so Ethernet continues to carry SSH. See the [upstream paging protocol](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/paging.c) and [initialization order](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/fw.c).

[Passive scanning](drivers/network/wifi/scan.h) uses the pinned 8265 API 36 command layout, 52 UMAC slots and a single scan plan. The driver requests the current radio profile and intersects it with the NVM channel map. MSI signals scan notifications, command replies and firmware DMA completions. Each pending operation keeps its original timeout. Initialization and calibration retain their calling context while command waits yield to the shared engine. The driver returns receive buffers in groups of eight across ring wrap. Hardware errors and a ten-second scan timeout stop the adapter. The [Wi-Fi panel](ui/apps/settings/wireless.h) reads the bounded result list without touching the radio in the paint path. See [iwlwifi scan setup](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/scan.c) and the [OpenBSD iwm driver](https://github.com/openbsd/src/blob/master/sys/dev/pci/if_iwm.c).

The [station driver](drivers/network/wifi/station.h) binds a single 20 MHz infrastructure station to an explicitly selected visible WPA2 network. It uses queue 5, a session-local MAC and eight owned TX pages. [WPA2](drivers/network/wifi/wpa.h) uses [the shared C radio module](drivers/network/wifi/crypto.c) and BearSSL for the SHA1 descriptor-v2 handshake, AES key unwrap and CCMP. The SSH exec request `wifi join` accepts a 65-byte record consisting of a one-byte SSID length, a zero-padded 32-byte SSID field and the 32-byte network-specific PMK. Treat the PMK as a secret. Use binary stdin over the existing authenticated channel only. No persistent profile is created.

The Wi-Fi lease has independent DHCP state and only answers local ARP and ICMP echo. Ethernet retains SSH and SFTP. There is no automatic reconnect, lease renewal, group rekey, roaming, WPA3 or mandatory protected management frame support yet.

## Ethernet DMA

The [Realtek driver](drivers/network/ethernet/dma.h) uses 256 receive and eight transmit descriptors. Each packet has its own 2,048-byte slot with 256 bytes of headroom. The receive path follows the ownership sequence in [r8168](https://github.com/mtorromeo/r8168/blob/master/src/r8168_n.c) and [r8169](https://github.com/torvalds/linux/blob/master/drivers/net/ethernet/realtek/r8169_main.c). Once the NIC clears OWN, core 0 checks frame status and length. The TCP stack borrows the receive buffer while it handles the packet. Core 0 then returns the descriptor to the NIC, including when the stack discards a frame.

ARP and ping replies reuse the incoming packet in place and swap slots with a free transmit descriptor. The TCP stack builds outbound IP packets in transmit slots. TCP socket buffers and SSH encryption still use separate storage. A busy TX check means the next descriptor belongs to the NIC. The TCP stack can retry when the slot becomes available.

The [controller setup](drivers/network/ethernet/controller.h) verifies the write-back mapping and the supported Realtek device before enabling coherent DMA. With bus mastering disabled, it clears the PCIe Enable No Snoop bit if needed and checks it by reading it back. If verification fails, the driver keeps explicit payload cache flushes. Both paths retain memory barriers at ownership changes. Run `net` to inspect the mode, swaps, lines flushed and busy checks.

## 64-bit workers and SIMD

Each secondary processor starts in a [private startup page](core/cpu/speed.S). The 16-bit and 32-bit stages install the GDT, PAT, PAE and long mode. [Startup](core/cpu/speed.h) mirrors the boot processor's top-level table below 4 GiB so a 32-bit CR3 load can reach the current mappings. Each worker enters the shared x86-64 image with a private 12 KiB stack. The [local timer](core/cpu/apclock.S) uses 16-byte gates and IRETQ. Interrupt handlers preserve the registers they use and leave SIMD registers alone. Workers have no preemptive task switching.

[SIMD setup](core/cpu/simd.c) runs on every core. It checks CPUID, enables XSAVE when supported, preserves existing XCR0 bits and checks XMM and YMM state before trying AVX. See [Intel SDM volume 1, AVX detection](https://cdrdv2-public.intel.com/843827/253665-sdm-vol-1-dec-24.pdf#page=359). AVX2 and FMA have independent feature checks. Baseline code targets x86-64 with SSE2. Only selected functions use wider instructions.

Run `simd` over SSH for per-core boot checks. Each core verifies a 256-bit copy if supported and compares the [five-tap FIR](core/cpu/fir.h) paths against a scalar checksum. Five timed batches of eight 1,024-input blocks choose the fastest verified implementation on that core. The report uses the median time per block. The boot core may run at a lower frequency before the speed request takes effect. Compare paths within each row. These timings exclude input generation and job reporting.

Core 0 services the console, filesystem and shared devices. Run `dma` in the F3 Console or SSH to see [per-core NVMe queues](core/ENGINE.md#choosing-a-workspace-reader). Use `dma desktop 1` and `dma remote 2` to select independent workspace readers when those queues are available. `dma reads 0` restores the boot default. All online cores stay awake. Idle workers check one cache line for commands and interrupt counts with interrupts enabled. This reduces dispatch latency and increases idle power. The filter keeps its history across blocks, and Xorshift32 preserves the original dependent sequence.

## RAM copies

The build routes linked `memcpy` calls through the [RAM copy routines](core/memory/copy.h). The boot CPU uses SSE2 until AVX passes verification. Copies of at least 128 bytes can then use 256-bit loads and aligned stores. Short copies and overlapping moves retain SSE2. Overlapping moves proceed backwards when the destination starts inside the source. Use these operations for ordinary RAM only.

Run `mem copy` to compare the scalar byte loop, SSE2 and the selected Native routine on warm write-back RAM. The [benchmark](services/reports/copy_bench.h) alternates their order over five trials per size and verifies the data outside the timed section. Each value is the median of five batch averages. These numbers describe repeated copies of the same buffers. They do not measure disk or network throughput.

## Development

[build.sh](build.sh) keeps symbols in `build/native.so` for debugging. Keep that file with its matching `build/native.efi` when investigating addresses. The linker drops unreferenced sections, including unused filesystem functions. The EFI has no COFF symbol table. It keeps the runtime relocation data, the uncompressed fonts and the existing GNU-EFI layout for zero-initialized data.

Use [the report writer](services/board.h) for bounded SSH diagnostics, including [desktop status](services/reports/desktop.h). Use [PCI configuration access](drivers/pci/config.h) for segment 0 and [PCI labels](drivers/pci/names.h) for both compact and full names. For measured intervals on any core use [ordered_time](core/timers/ordered.h). Ordinary clock reads still use [ticks](core/timers/tsc.h).

Set the release version in [VERSION](VERSION). The build and checks call [version.sh](version.sh) to generate the C version strings.

Run [check.sh](check.sh) for host checks including DHCP retries, delayed replies, connection routing and display states. [check-storage.sh](check-storage.sh) runs a test image under QEMU with synthetic media. [check-dual.sh](services/console/check-dual.sh) exercises the console over an isolated network. Keep VM hooks in [tests/vm/boot.h](tests/vm/boot.h) behind NATIVE_VM_TEST. A real cable test also requires observing the physical link drop and a new DHCP ACK on the same boot.

## Desktop internals

[Settings](ui/adapters/settings.h) loads the latest valid [workspace record](ui/adapters/settings_file.h) after storage and CPU startup. Each control updates its own fields. A one-shot deadline coalesces edits. The desktop task takes a snapshot, checks the on-disk generation under the workspace lock, writes the alternate record and reads it back. Pending edits during a suspended write go into the next snapshot. The foreground dispatcher drains pending changes before a requested power action.

[Screen blanking](ui/desktop/saver.h) samples real keyboard and mouse activity on the existing status refresh. The desktop sends a single black scene through the regular compositor and keeps servicing changes to display topology. HID reports wake immediately. The driver absorbs the waking key chord or held mouse buttons through release.

Use `NATIVE_VM_RESTART=1 bash check-storage.sh` to launch two independent VM processes on one temporary NVMe disk. The second boot must restore the confirmed mode, clock setting and blanking interval.

[Desktop](ui/desktop/desktop.h) composes the shell, windows, controls, input and applications as one freestanding C translation unit. The same composition runs in host tests. The xHCI path queues HID input. Core 0 drains it outside the controller handler so opening a folder cannot recursively enter the USB driver. A single window per app shares focus, title bar, taskbar, resize and menu handling. The US keyboard map covers printable ASCII. The clock advances from firmware time sampled at launch.

[Vertical scrolling](ui/controls/scroll.h) uses one row range, track and thumb for drawing and input. Use `scroll_rows` for a viewport and connect it in `app_scroll`. Console stores its distance from the end to follow new output. Files and About store the top row. [About](ui/apps/settings/about.h) uses font advances to wrap text and draws visible lines only. It advances on the existing desktop tick when requested.

The live [strip compositor](display/strips.h) checks for timer and device interrupts between damaged rows. It resumes at the saved position on the next turn. Both scene lists stay intact until the frame has finished. The desktop command reports successful presentations in addition to drawing command count.

### USB input

[Interface discovery](drivers/usb/host/config.h) walks the first configuration and selects alternate setting zero. [HID binding](drivers/usb/classes/hid/bind_hid.h) tries declared report interfaces, then generic HID reports, then Boot Protocol for any unfilled role on a boot-capable interface. A receiver can provide a keyboard and relative pointer on separate interfaces or share one interrupt endpoint. Only one driver owns each endpoint. A working sibling can remain available if a protocol request fails and the control pipe recovers.

The keyboard parser recognises the standard modifier byte and six-key array, including numbered reports. It sends lock LEDs only for a supported output format or a negotiated boot keyboard. Unrecognised vendor and bitmap reports need a supported boot alternate or a separate decoder. Device Manager and `usb` show the negotiated input mode.

The [HID parser](drivers/usb/classes/hid/hid.h) reads at most 2,048 descriptor bytes at connection. It tracks input offsets independently for up to eight report IDs, including padding. It handles signed relative X, Y and wheel fields from 2 to 16 bits and up to 16 one-bit buttons. Standard boot mice retain basic movement and three buttons when the layout is unsupported. Feature negotiation for wheel multipliers and vendor modes is outside this driver. See [USB HID 1.11](https://www.usb.org/sites/default/files/hid1_11.pdf).

Files reads 16 entries per page, releases handles after each operation and refuses changes during an SFTP transfer. Text preview reads up to 3,456 bytes or 48 lines. Navigation keeps eight history entries. The local console has 96 lines of scrollback. Use SSH for administration and SFTP for uploads.

The [renderer](display/README.md) records layers shared by every desktop view. System shares the Settings layout. Task Manager uses the existing CPU and RAM history. Network, hardware and clock updates keep running independently of which window has focus.

#### Task Manager

Each open application window has a [lifecycle record](core/lifecycle.h). Minimising preserves its PID. Closing and relaunching assigns a new PID. Applications cooperate in a shared address space. End task asks an application to close and cannot interrupt a stuck callback.

* **Processes** measures input, window body and app callbacks on core 0. Nested calls charge the innermost owner. Time parked on the I/O stack is excluded. CPU is the fraction of one core spent in those callbacks during the latest sample. Interrupts can contribute to elapsed time. Properties shows the call count and cumulative TSC ticks. Data counts selected static structures, which remain allocated after close. Shared buffers and untracked allocations are excluded.
* **Performance** shows each core and memory history. The sidebar CPU figure averages the logical CPUs. Memory shows system-wide use.
* **Services** shows Ethernet, SSH/SFTP, wireless, audio and driver management. On a provisioned machine you can stop and start the SSH listener between clients while the web service is idle. The choice lasts until reboot. The transport restarts on the existing lease.
* **Drivers** reads PCI and USB bindings from the Device Manager inventory. **Events** shows cumulative input, network, timer, display and interrupt counters.

Use Left and Right to change views. In Processes, Up and Down select a row, Space toggles Properties, Enter focuses the app and Delete requests close.

[Pointer transfers](drivers/usb/classes/hid/input.h) reuse one existing DMA page. At intervals of 1 ms or faster the controller can keep up to eight buffers posted within 1,024 bytes. A second HID interface needs one additional 4 KiB transfer ring. The keyboard, LED and pointer buffers do not overlap. Device Manager and `usb` report the scheduled interval and average accepted reports per second. The latter can fall to zero at rest. The [ring fixture](tests/usb/mouse_ring_test.c) simulates completions and time, so use a moving physical mouse to measure sustained throughput.

### Where to make a change

| Area | Source |
| --- | --- |
| App IDs, launch order, shortcuts and action IDs | [App catalog](ui/apps/catalog.h) |
| App names, colors, initial bounds and event handlers | [Window registrations](ui/apps/apps.h) |
| Application views | [Files](ui/apps/files), [Notepad](ui/apps/notepad), [Console](ui/apps/console), [Task Manager](ui/apps/monitor), [Settings](ui/apps/settings) |
| Activation, stacking, minimize, maximize and close | [Windows](ui/windows) |
| Reusable bounds, painting and text fields | [Controls](ui/controls) |
| Desktop, taskbar, menus and frame submission | [Shell](ui/desktop) |
| Event queue, keyboard shortcuts, US layout and pointer dispatch | [Input](ui/input) |
| USB keyboard usages, modifiers and boot reports | [Key definitions](drivers/usb/classes/hid/keys.h) and [report decoder](drivers/usb/classes/hid/keyboard.h) |
| Live measurements and device status | [Telemetry](ui/adapters/telemetry.h) and [Native adapter](ui/adapters/native.h) |
| Model labels, CPU request range and wallpaper path | [Platform profile](platform/profile.h) |

Control geometry uses logical coordinates. Buttons with negative horizontal offsets stay anchored to the right edge. Drawing and hit testing use the same rectangles. The [layout tests](tests/ui/layout_test.c) check the gaps, edges, sidebar and dialogs at three window sizes. Changing a Settings action starts with its descriptor in [actions.h](ui/apps/settings/actions.h). Keep the keyboard and pointer paths calling the same action.

The platform profile describes this build. Disk identification and permission checks stay in [optiplex.h](platform/optiplex.h). The CPU driver still validates speed requests independently. GCC uses size optimization for desktop composition and restores the previous options afterwards. The shared pixel renderer and device drivers keep their existing optimization settings.
