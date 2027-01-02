# Native applications and drivers

Applications linked into NativeOS can prepare INT8 layers from C arrays or [load a NIM1 file](../inference/README.md#load-a-model) through [inference.h](inference.h). See the [C examples and ownership rules](../inference/README.md).

Native runs [Elapsed](elapsed.c) through the [public C interface](native.h). The desktop provides windows, a text label and one-shot alarms. The [built-in PCI registry](../drivers/registry.h) selects hardware independently of the installed driver interface in [driver.h](../dev/tiny/include/driver.h).

## Integrating with the desktop

Choose **Start → Elapsed** twice to open two independent timers. Each starts at zero. F9 minimises the active window. Click its clock on the taskbar to restore it. Ctrl+W closes it and cancels its alarm. Opening Elapsed with both slots occupied restores the less recently focused window. The local Console also accepts `elapsed` and `elapsed stats`.

The [foreground host](../apps/elapsed.h) follows three rules.

1. [Dispatch](../core/dispatch.h) delivers one event in the outer foreground after checking power and I/O ownership. Pending app work prevents idle only when eligible. A two-bit ready set and a rotating cursor give both slots a turn.
2. The host snapshots each label before starting a frame. A [window body](../ui/apps/elapsed.h) returning zero pauses at `body_row`. A later publication marks the next frame dirty. The snapshot remains valid even if the app closes during paint.
3. The timer callback queues a delivery. Only the main foreground turn enters app code. No app receives a framebuffer, device handle or filesystem lock.

## Stage checklist

These checks track NativeOS.iso. The Dell profile is a separate hardware test target. The original desktop and engine baseline was Native 20.23 (`00618c0`). Native images and installed drivers run with full system privilege.

- [x] **2A · C contracts** — GCC and Clang build the same two exports without imports or relocations. [Host tests](check.sh) cover ownership conflicts, DMA retirement, tick wrap and stale handles.
- [x] **2B · Elapsed** — [Window tests](../tests/ui/elapsed_test.c) and QEMU cover two instances, minimise, restore, replacement, interrupted drawing and final alarm removal.
- [x] **2C · Intel HDA** — [Registry tests](../tests/audio/hda_registry_test.c) check 3,840 PCI combinations, unsupported devices and passive discovery. Device Manager and Console share one binding. QEMU confirms playback and capture.
- [x] **2D · Mixed load** — The [VM test](../tests/vm/boot.h) overlaps HDA playback, 16 keys, an injected ARP request and an NVMe read. It closes an installed window mid-paint and checks workspace handles, alarms and pages. `check-storage.sh` prints timing and memory. The physical Dell comparison was skipped.
- [x] **3 · Independent apps and drivers** — Both pinned Elapsed versions pass replacement and removal tests. [QEMU EDU](../tests/vm/modules.h) checks simultaneous owners, failed replacement, detach, page release and shutdown.
- [x] **4 · Offline packages** — [Store tests](../packages/check.sh) cover partial writes, interrupted activation, dependency repair, downgrade refusal and removal with user files intact.
- [x] **5 · Distribution** — Manual pushes to both repositories were verified against the same `main` commit. The [catalogue checks](../packages/check.sh) verify the signed seed, Pages copy and simulated release downloads, including interrupted transfers.
- [x] **6 · Online Store** — The [HTTPS checks](../network/https/README.md) fetched the signed generation 4 Pages catalogue. [Live media](../media/check.py) also passed offline fallback and dependency installation.
- [x] **7 · Live and installed systems** — [Live](../media/check.py), [installation](../media/check-install.py) and [update](../media/check-update.py) checks cover unchanged disks on cancellation, SATA, NVMe, release activation, recovery and rollback.
- [x] **8 · Native development** — [Compiler tests](../dev/check.sh) and [VM execution](../tests/vm/nxcompile.h) cover local compilation, save, reload, offline removal and repair. The bundled recovery copy is intentional.

## Public C interface

The small header `native.h` and example `elapsed.c` define the Elapsed contract. The two exports are a pointer-free `native_app_info` record and a function called `native_app_step`. Metadata is checked before any call. The host supplies a read-only service table, an opaque instance handle, zeroed instance state aligned to 16 bytes and one event.

| Record | Size on x86-64 | Lifetime |
|---|---:|---|
| App metadata | 24 B | Immutable for one build |
| Services | 40 B | Owned by host, borrowed for the call |
| Event | 24 B | Borrowed for one call |
| Elapsed app state | 8 B | One allocation within the instance arena |
| Existing Native timer | 24 B | Host-owned until cancellation or delivery |

These are record sizes. Window storage, labels, code, stack, alignment, allocation bookkeeping and any security boundary cost additional memory.

**Binary contract.** Use the [x86-64 System V calling convention](https://gitlab.com/x86-psABIs/x86-64-ABI), little endian, natural alignment, freestanding code, 16-byte stack alignment at calls and no red zone. Preserve nonvolatile registers and FP controls. Assembly uses this same contract. Keep EFI calling conventions, compiler-specific structures and internal device pointers private. Version 1 starts at minor 0. Require matching major, sufficient minor, complete known prefixes, zero reserved fields and all required grants. Future minor versions append fields. Check the entire advertised range against its containing object before interpreting any record.

**Identity.** A stable package ID names an installed product. A particular build has a version and digest. Each launch receives a fresh nonzero instance handle with slot and generation. A host window gets its own handle. A device binding has a separate lifetime. Never derive these IDs from a menu position, disk path or PCI enumeration index. Retire a slot before its generation can repeat.

**First two calls.** `set_text` synchronously copies up to 96 bytes of printable ASCII into a host-owned label. The limit belongs to this first widget. The host clips the label within its standard window. `wake_at` replaces one outstanding alarm for this instance. No allocation per event. The host validates the current caller and its grants on every request. A failed call leaves the preceding valid state intact. Later services can extend the table after a measured use case.

**Time.** Deliver `N_OPEN`, `N_TIMER` and `N_CLOSE` on the main foreground turn. The host opens a standard window before `N_OPEN`. `now` and `due` are core-0 TSC ticks. Zero is a valid deadline. Use `timer_at_ticks` and `timer_cancel` in production so the existing alarm is reprogrammed. Intervals must be shorter than 2⁶³ ticks. Reject exactly half a wrap and treat a past deadline as ready for a later turn. Convert relative time once with the existing checked, round-up conversion. A timer event retains the original deadline and samples delivery time separately. No nanosecond latency guarantee.

**Foreground contract.** One ready instance receives one bounded event per eligible turn, in round-robin order. Use a ready list with one entry per runnable instance. A timer callback only sets its host-owned ready flag and original deadline. Replacement clears a superseded pending event. Never enter app code inside an IRQ, a timer callback, `io_advance`, a borrowed I/O stack or a paint callback. Near a command deadline defer the app, retaining its readiness. Include eligible ready work in `engine_delay` and recheck timers after the step. No extra periodic clock or idle scan. Keep explicit worker selection. A future job service will name the worker and pass a relative duration.

**Close.** Prioritise close over a queued timer. Reject new requests, cancel the alarm and invalidate queued deliveries. Send one final `N_CLOSE` to a responsive app with services closed. `N_FINISH` or an error returned from a step instead ends execution directly. Release all resources through host cleanup, even on failed open. Retain any referenced buffers and code until callbacks, frames and device work retire. Ignore stale generations. A cooperative callback that never returns cannot be rescued by a queued close.

The [window registry](../ui/apps/apps.h) includes fixed entries for Store and two Elapsed windows. The five desktop shortcuts retain their positions. The `nav_request` wire IDs stay independent of launcher order. F5 opens Settings except while Notepad is active, where it runs the current C document.

## Private driver interface

The [driver engine](../drivers/engine.h) captures firmware resources before exit, detects display and audio hardware and Wi-Fi after PCI discovery, then starts wired networking, USB controllers and storage once DMA and interrupt routing are ready. USB startup is independent of DHCP. Each controller sends hot-plug events through the same [binding code](../drivers/bind.h) used at startup. The data volume supplies verified Store profiles and [explicitly installed PCI drivers](../drivers/modules/README.md#install-for-subsequent-boots). The loader and Device Manager share the same built-in ownership decision.

The [PCI registry](../drivers/registry.h) supports device IDs and masked class and revision rules. The [HD Audio adapter](../drivers/audio/inventory.h) recognises three Intel controllers without starting playback.

1. **Discover** once per topology change. Read cached device identity for matching. The present PCI inventory covers segment 0 and up to 128 entries. Report truncation before claiming a complete scan.
2. **Match** by bus-specific metadata. The PCI proof checks exact vendor/device plus masked class and revision. Keep display order separate from selection. Preserve current HDA first-match behaviour. For overlapping future rules, prefer an exact supported revision and reject unresolved ties. USB matches require an interface, alternate setting and connection generation. Never assume one driver per USB device.
3. **Claim** the device generation once. Validate resources and platform policy before activation. Existing RTL8168H BAR, revision and XID checks remain mandatory. Its XID probe can change decode state, so it belongs outside pure matching.
4. **Start** HDA only on request. The audio driver owns activation and shutdown. Device Manager reads its current state and failure reason.
5. **Run** with the existing owner for each controller ring. A driver instance may manage several rings. Keep direct transfer paths. Submit new work from the outer dispatcher, outside `io_advance`. Add no idle drivers to the work list.
6. **Quiesce** by refusing new requests, draining callbacks, stopping transfers and accounting for outstanding IRQs and DMA. A timeout alone cannot release pages. Keep unproven resources quarantined and the driver resident. Boot-critical replacements activate on a later boot.

Device Manager reads a snapshot containing identity, candidate, binding generation, state and failure reason. Distinguish detected, starting, active, draining, failed and absent. Losing Ethernet link changes connectivity while the controller can remain active.

## Applications and distribution

### Phase 3 · Independent applications and drivers

Run `bash apps/build.sh build` from `source`. GCC produces independent x86-64 [ELF64 relocatable objects](https://gabi.xinuos.com/elf/02-eheader.html) in `build/elapsed1.o` and `build/elapsed2.o`. The versions display `0 s` and `0 sec` respectively. Native links the built-in fallback separately. A signed catalogue can install either pinned build. The loader also recognises the byte-exact reviewed distribution build of v2 so that changing workstation compilers need not invalidate the bundled release.

The [ELF loader](../apps/elf.h) checks the complete pinned object, sections and ABI. It copies the reviewed text directly into allocated RAM. Each installed timer gets its own 4 KiB code page until the window closes. The [window adapter](../apps/elapsed.h) accepts a bounded label and one-shot alarm request. Removing a package leaves a running instance intact. New launches then use the built-in timer.

Press **F3**, enter `app c`, and choose **Run → Run x86-64**. A [locally compiled program](../apps/x64/README.md) can return a result or open a standard window. Each application event runs trusted ring-0 code in the shared address space and returns a checked reply. Save the program to the workspace and launch it from Files or Console. Installed drivers use the same NX64 image format at CPL0; see [installed PCI drivers](../drivers/modules/README.md).

The [driver extension](../drivers/audio/README.md) loads signed preview instructions after matching the audio hardware. Each stream retains its own copy until preparation ends. The built-in driver keeps the controller, IRQs and DMA pages.

[Installed PCI drivers](../drivers/modules/README.md) are trusted x86-64 code at CPL0. New images keep their code, data and stack in one allocation in the shared address space. The driver has full kernel memory and hardware access. Every load answers the NRD1 mailbox protocol (`ND_IDENTIFY` and later events). The host-mediated operations are optional: the mailbox can select an unoccupied PCI function by class, revision and optional ID, return a validated configuration snapshot for the PCI profile, and expose fixed reads for PCH and AHCI. An `ND_EDU` driver receives its PCI config address, BAR0 location and a scratch DMA page address, then owns the BAR directly; there is no VT-d domain or host-mediated transfer path. Replacement validates a candidate before releasing the previous image. Unload detaches the driver and frees its image pages. A ring-0 driver can access other devices directly without the mailbox operations.

Use `elapsed stats` for live instances, alarms, skipped periods, worst delivery delay and longest step in core-0 TSC ticks. The private allocation count excludes code linked into the host, package cache and renderer.

### Phase 4 · Offline package management

**Start → Store** lists Elapsed, Counter, the ALC255 audio profile and the HDA preview filter. The first row is selected by default. Use Up or Down to change rows, **I** to install or update, **Enter** to open, **Delete** to remove, and **R** to import a signed catalogue from `/usb/native.cat` or `/workspace/native.cat`. A running timer keeps its original version until close. Close an existing window to free a slot before testing a replacement. Counter opens an editable scratch copy in Notepad.

The [offline store](../packages/store.h) stages versioned files under `/workspace/.native-apps`, reads them back and writes alternating receipts. Recovery checks each candidate before activating it. Signing a catalogue cannot extend the executable allowlist. The local Console supports `store list`, `store refresh`, `store install elapsed`, `store update elapsed` and `store remove elapsed`. The same verbs accept `counter`, `alc255` and `hdafilter`.

### Phases 5–6 · Online distribution and store

Follow the [guide](../../GUIDE.md) to build NativeOS.iso. The [draft release](../../.github/workflows/native-preview.yml) runs separately on request. The [catalogue tools](../packages/README.md) verify a specific GitHub release asset. The Pages and ISO copies of the catalogue must match. Version 21.1 pins an owner public key. The signing file stays outside Git. Existing 21.0 receipts are accepted only with an exact match to the archived signed manifest.

The desktop verifies the signed catalogue after storage starts and keeps local apps available offline. On x86-64, press U in Store for a [post-handoff DNS and TLS download](../network/https/README.md). The Store verifies the filter's required profile before activation. A normal Store refresh leaves the running EFI image unchanged. See [offline system updates](../media/updates.md) for the separate installer workflow.

### Phase 7 · Live or installed

[NativeOS Live](../boot/x86/multiboot/README.md) starts offline with a RAM workspace. In Live mode the taskbar displays **Live / RAM** and Computer reports RAM for the workspace. App installs last until power off. The [drive planner](../media/partition/install.py) can create a dedicated partition from free space on an NVMe or SATA drive, prepare a blank drive, or shrink an eligible FAT32 data partition. Every save needs explicit confirmation. The [shared media host](../media/partition/README.md) handles NTFS and ext4 in the same installation session. The original Dell boot policy remains separate.

### Phase 8 · Native development

Notepad's [C subset](../dev/README.md) compiles the current document to bounded interpreter instructions. Choose **Run → Run C subset** or press F5. Select **Run → Run with TinyCC** for the [isolated RV64 compiler](../dev/tiny/README.md). The compiler and its output run entirely on the target. The [local app interpreter](../apps/README.md) provides bounded window, keyboard and timer access. Choose **Run → Run x86-64** to compile the current document to native code. **Build .nx64...** exports it. Pinned Elapsed builds still use a workstation compiler.

## Reproduce the proof

Run `bash check.sh` from `source` on x86-64 Linux or WSL. The [app test](../tests/ui/elapsed_test.c) executes both objects from private read/execute mappings, changes each byte in turn, checks every truncation, and exercises two instances across a tick wrap, an interrupted paint, delayed delivery, update and removal. `bash sdk/check.sh --desktop` runs the standalone checks and the [hardware inventory test](../tests/audio/hda_registry_test.c). Set `EFI_PREFIX` to the absolute GNU-EFI installation prefix when it differs from `/usr`.

`bash check-storage.sh` runs the [VM checks](../tests/vm/boot.h) on disposable disks. It exercises a Store install from a signed workspace catalogue, a reload, audio playback, the installed callback after removal, and teardown. The VM image contains destructive test operations and belongs only on synthetic media.

Use `bash sdk/check.sh` and `CC=clang bash sdk/check.sh` for the standalone compiler checks. The host linker loads a freestanding object and a separately instrumented version runs under address and undefined-behaviour sanitizers. The tests use synthetic inputs. Timing and RAM use on a physical machine remain unmeasured.
