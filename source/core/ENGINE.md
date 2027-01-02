# Native execution engine

Native runs one cooperative event loop per online core. Each hardware queue
has one CPU owner. The owner posts descriptors, handles notifications and
retires completed requests. The device transfers the bytes. Independent
queues can make progress simultaneously.

## CPU identity

[CPU topology](cpu/topology.h) assigns consecutive logical IDs for one boot.
ID 0 runs the foreground. The console, Settings and worker queues use the
same IDs. A discovered worker that fails to start stays offline at its
assigned index. Dispatch does not search the topology.

[ARM](../boot/arm64/topology.h) maps each physical slot to a logical ID at
worker entry. [x86-64](../boot/x86/multiboot/processors.h) reads enabled
processor IDs from ACPI and uses CPUID to group threads, cores and packages.
Without usable domain widths it reports one core per accepted APIC ID.
The x86 worker startup path accepts IDs 0 through 254. i686 runs one CPU.
[EFI development builds](../boot/x86/efi/processors.h) use MP Services.

## One DMA engine across the system

Each driver calls the [channel API](dma.h) on the CPU that owns its queue.
It describes the hardware operation, validates completion evidence and
performs any device-specific reset. The engine owns admission, generation
numbers, publication barriers, outstanding counts, deadline tracking,
cancellation and retirement. Interrupts are hints. Only a matched hardware
completion or a confirmed stop can release device-visible memory.

| Path | CPU owner | What a channel tracks |
| --- | --- | --- |
| NVMe admin, writes and ESP | 0 | One ordered command, including FUA writes |
| NVMe workspace reads | 0 or selected worker | Up to four tagged commands per group, all tags must retire |
| AHCI | 0 | One command slot until completion status and byte count agree |
| RTL8168H and VirtIO Ethernet | 0 | Separate RX and TX rings, descriptor ownership or used entries |
| xHCI | 0 | One command ring per controller and control, interrupt, bulk or isochronous transfers per endpoint |
| USB audio | 0 | Each isochronous endpoint's posted packets and progress watchdog |
| HD Audio | 0 | One cyclic stream per direction until RUN clears |
| Intel 8265 | 0 | RX, frame TX, command or firmware transfer, and pinned firmware pages |
| Intel QuZ | 0 | Firmware, command, RX stream and TX completion |
| Display | 0 | Intel scanout latch, DISPI readback, VirtIO fence or Pi blit completion |

The common API adds no central request queue. Core 0 handles system drivers
locally. Independent worker queues can continue during a long turn on core 0.
A busy core 0 can still delay its own submissions and callbacks, including
the next group requested by a filesystem client. CPU rendering and ordinary
memory copies remain CPU work. The scanout channel does not provide a 3D engine.

[Device dispatch](devices.h) advances the same pending work in the main loop
and when an I/O caller has parked. A parked owner retains its locks. A narrow
checkpoint may service independent Ethernet and USB events without starting
another filesystem call. [DMA32 allocation](memory/dma_pages.h) checks the
entire range, alignment and cache policy before publication. The boot NIC and
NVMe allocations have the same address constraints. A rejected unpublished
allocation goes straight back to the allocator.

## PCI interrupt routing

The [PCI inventory](../drivers/pci/index.h) indexes the enumerated functions
by base class. Built-in and installed drivers use that inventory. A driver
with a partial class mask searches all functions. The driver engine owns
binding and startup. Device Manager reads the resulting bindings.

The [PCI interrupt engine](interrupts/routes.h) owns routing and teardown.
RTL8168H and Intel 8265 request MSI. HDA, AHCI and xHCI request one
MSI-X slot with MSI fallback. VirtIO network and display require MSI-X.
NVMe prepares its admin route before
creating queues and arms it before Identify. Additional queue slots use the
same [CPU identity check](interrupts/target.h) as INTx. A worker's slot
stays masked until its queue pair exists.

[Installed PCI drivers](../drivers/modules/README.md#request-pci-interrupts)
use the same route selection and release code on x86-64. The interrupt
handler sets one bit per owner. Core 0 dispatches one pending owner per
turn without scanning driver slots or calling installed code in the ISR.

Drivers keep their sources quiet during setup and acknowledge device
causes before releasing DMA buffers. After stopping a device, use
`irq_stop` to retire its route. A failed release preserves ownership
for retry. A failed interrupt setup leaves the device offline.

[QuZ](../drivers/network/wifi/quz/README.md) uses two MSI-X slots or a single MSI.
On x64, QuZ and xHCI can share a level-triggered INTx pin on core 0.
A stopped xHCI host may try that pin only after confirming that both
message routes are inactive. i686 requires MSI-X or MSI. Pi 4 routes
the PCIe line through the GIC.
The [INTx engine](interrupts/intx.h) accepts an explicit core for each line.
Devices sharing the line must agree on its destination. Other lines may
target online workers with their own IDT gates and DMA queue wake counters.
Each gate checks its core's active sources and masks only requesting
devices before EOI. The driver acknowledges and reenables its own source.
The last release restores the original I/O APIC entry.

Pin routing requires a [direct firmware MP assignment](../drivers/pci/pin.h),
a masked I/O APIC input and direct DMA mode. Native rejects unmanaged live
sharers, incompatible trigger modes and ambiguous mappings. ACPI link
devices need a separate routing implementation.

## Motherboard DMA discovery

[ACPI discovery](../platform/acpi.h) walks the XSDT once with the board scan.
The clock and reset code consume FADT, sensors use WDAT and the
[IOMMU handoff](../platform/iommu.h) reads DMAR or IVRS after ExitBootServices.
Device Manager > Computer and the board and dma commands report the cached
mode. The `dma` command shows mapped 4 KiB pages, invalidation failures,
denied requests and the last rejected PCI requester.

Drivers allocate through `dma_pages` or check `dma_access` for a preallocated
buffer. The device address stays equal to the physical address. No table
work runs on the packet or interrupt path.

* **Native** operates one segment-zero unit with supported PCI scopes.
  [Hardware setup](../platform/remap.h) handles legacy Intel VT-d with
  register invalidation and AMD-Vi with an unsegmented device table.
  When translation is active, Native copies existing requester entries
  and reserves their domain IDs before switching roots. Firmware tables
  stay reserved. Each claimed requester gets a [private map](memory/domain.h)
  populated only for its buffers. Native uses aligned 1 GiB and 2 MiB
  leaves when a complete leaf fits inside the grant and hardware supports
  it. Intel uses CAP.SLLPS and AMD uses standard host page-table levels.
  Edges use smaller leaves. Existing directories stay in use until the
  last grant retires. The mapped count stays in 4 KiB units.
  Stop and drain the device before
  `pages_put`. The allocator waits for invalidation before reuse and frees
  the table tree on the last release. Unconfirmed invalidation pins memory
  and blocks new grants. On admission and release, Native checks the
  endpoint ID, class, revision and BARs against its boot inventory.
  An observed mismatch revokes the requester and pins its buffers until
  reboot. These checks do not detect every surprise removal or identical
  swap between checks. Native does not own PCIe slot hot-plug interrupts.
* **Identity checks** keeps active firmware mappings when Native cannot
  manage the configuration, including multiple units or reserved regions.
  [Admission](memory/iommu.h) requires every active unit to map the full
  buffer read/write at its physical address. Supported leaves are 4 KiB,
  2 MiB and 1 GiB. Unreadable or unsupported mappings are denied.
* **Direct** uses no page walks when translation is inactive and Native
  cannot start a supported unit, or when there is no DMAR or IVRS.
  **Blocked** refuses new DMA if discovery or a hardware switch fails.

There is no device passthrough or sandbox for trusted Ring 0 code.
See [Intel VT-d](https://cdrdv2-public.intel.com/831418/vt-directed-io-spec.pdf)
and [AMD 48882](https://www.amd.com/content/dam/amd/en/documents/processor-tech-docs/specifications/48882_IOMMU.pdf).

Host tests in `tests/memory/{iommu,domain}_test.c` cover table formats,
admission, release and failure cases. Set `NATIVE_VM_IOMMU` to `intel` or
`amd` for `check-storage.sh` to require live translation. The guest seeds a
mapped EDU page, repeats discovery with translation on, checks the copied
context, and verifies separate driver mappings through replacement and unload.

## Ownership

Each online CPU owns one foreground loop, one ordered timer queue and one local
alarm. Only that CPU changes its list or programs its alarm. Zero-initialize
each timer before first use. Cancelling an armed timer takes constant time,
including while it awaits its turn in the ready batch. The queue releases
a deferred timer before calling its handler, so that handler can rearm it.
A different queue cannot claim the timer while it is armed.

### Direct timer callbacks

`TIMER_DEFERRED` is the default. Choose `TIMER_DIRECT` for a bounded
integer-only signal that must be able to preempt foreground work. Keep the
same timer API and configure the callback and mode before submission.

```c
static volatile unsigned expired;
static TIMER_IRQ_FN void mark_expired(NativeTimer *self,uint64_t late){
    (void)self;
    (void)late;
    expired=1;
}
static NativeTimer alarm={.mode=TIMER_DIRECT,.fire=mark_expired};
static int start_alarm(void){
    return timer_after_us(100,&alarm);
}
```

The local timer vector checks at most eight entries in the same sorted
queue before acknowledging the interrupt. It checks the actual deadline,
marks each due direct timer once and leaves the links intact. The foreground
publishes a complete forward link in one store, detaches a batch and accounts
for delivered timers without calling them again. This keeps long insertion
walks interruptible. A direct timer that the foreground claims first runs
there once. Overdue requests need no extra interrupt. Entries beyond the
bounded batch remain runnable. When the next deadline is in the future,
the handler reads the clock once to rearm the alarm. If the deadline
has already arrived, it continues the same batch instead. It never waits
for a deadline inside the interrupt. Workers use the same rule.

Keep the timer alive and its mode and function unchanged until retirement
or cancellation. Cancellation removes a linked timer and cannot undo a
callback that already ran. Set `.wake=1` when the caller needs to resume as soon
as its callback retires. A timer without a callback always wakes its owner.
Retiring a different timer cannot repeat the signal. Direct callbacks must
work in either context.
Use only IRQ-safe integer operations. No queue edits, floating point, SIMD,
allocation, waits, driver calls or re-enabling interrupts. The foreground
owns rearming and all heavier work. The settings timer only raises a flag.
Worker benchmark expiry follows the same rule.

The x86-64 vector uses TSC deadline or the APIC countdown. i686 retains
its PIT one-shot and ARM64 uses the physical counter and GIC. Direct mode
never advances the deadline or adds a busy wait.

Before firmware handoff Native reads package, core, thread and APIC IDs
from UEFI MP Services.
CPU 0 is the boot processor. Up to 64 healthy logical CPUs with APIC IDs
below 255 are addressable. Each additional CPU needs one low startup page
and four pages for its stack and interrupt table. Native admits a worker
only after identity, acknowledgement and a local timer interrupt agree.
Missing MP Services leaves CPU 0 available.

Run `cores` over SSH for the logical IDs. Use `core 12 start fir`,
`core 12 status` and `core 12 stop` to target a particular worker.
The engine never moves jobs between CPUs. Task Manager scrolls through four CPU
charts at a time. Device Manager shows socket, core, thread and APIC IDs.

Core 0 discovers devices, configures queues and owns filesystem ordering,
writes, the boot partition, networking, USB, audio and UI state. Cores 1–3
can own independent NVMe read queues alongside their compute jobs. Each
worker has separate mailboxes for compute jobs and device requests.
A callback runs on the CPU which queued it. A remote producer publishes a command.
The destination validates it and schedules locally. Avoid comparing absolute TSC
values between CPUs. Pass relative durations or a command with local timing rules.

### Shared CPU performance control

Settings and the local and remote `freq` commands call the same
[frequency engine](cpu/frequency.h). The SSH transport carries commands.
The engine dispatches requests through the existing CPU mailboxes and reads
each worker's acknowledgement. It never schedules compute jobs.

Use `freq` to inspect the current request, `freq 50%` to request half of
each CPU's highest reported performance level, or `freq max` to request
its highest level. Each CPU clamps to its own minimum. Readback confirms
the request. The measured active MHz depends on hardware, load and power
limits. [Intel HWP](https://docs.kernel.org/admin-guide/pm/intel_pstate.html)
and [AMD MSR CPPC](https://docs.kernel.org/admin-guide/pm/amd-pstate.html)
are enabled on first request when advertised by every managed processor.
These percentage settings last for the boot. The calibrated Dell profile
also accepts MHz and retains its existing saved preference. Shared-memory
CPPC and virtual machines without a physical control interface are read-only.

To exercise SMT startup, run check-storage.sh with NATIVE_VM_CPU=EPYC-Milan,
NATIVE_VM_CPUS=32, NATIVE_VM_SMT=2 and NATIVE_VM_IOMMU=amd. The VM uses
mock clock controls. The host tests exercise register selection and readback.

### Choosing a workspace reader

Run these commands in the F3 Console or over SSH. Choices last for this boot.

| Command | Effect |
| --- | --- |
| `dma` | Show NVMe assignments, queues, status, IRQs and read groups, then live and draining channel counts on core 0. |
| `dma desktop 1` | Send desktop workspace reads to core 1. |
| `dma remote 2` | Send remote file reads to core 2. Both clients can now read concurrently. |
| `dma reads 3` | Set all clients and the default to core 3. They share that queue. |
| `dma reads 0` | Restore the boot default for all clients. |

Core numbers are explicit. A busy, missing or failed selection leaves the
previous assignments intact. Live mode uses RAM, so it has no NVMe queues.
Each available worker needs an extra controller queue pair, MSI-X entry,
valid doorbells and six pinned pages (24 KiB). Native checks those resources
at boot. A controller granting fewer pairs exposes fewer choices. Starting
workers does not require Dell frequency control.

Core 0 admits a read against the verified volume and publishes a relative
range. The selected worker checks the bounds again. It posts up to four
commands, receives its local interrupt, verifies completion tags, acknowledges
the device and publishes the result. It can finish that group while core 0
is busy. The client still needs core 0 to collect the bytes and request any
next group. A reader waiting for a busy queue does not block another queue.
Readers preserve order on their own queue. A waiting writer or ESP request
fences subsequent readers and waits for all previous readers, including workers.
The controller, memory bus and caches are still shared.

## One foreground turn

Native schedules callbacks and resumable tasks. Desktop apps have no dedicated
OS threads. A task that parks on I/O saves its stack pointer and resumes on the
same core. Interrupt handlers can signal new work while a callback runs.
The next foreground callback waits for the current one to yield or return.
Separate online cores can run in parallel.

1. Observe pending work and sample the local TSC. Take the earliest due timers in
   stable order, up to eight. A deferred callback may cancel a peer or rearm itself. Work
   submitted during dispatch is eligible on the next turn. An overdue head keeps
   the dispatcher runnable. A large due list cannot monopolize turns by recursion.
   A batch that releases a wake-only timer returns control to its owner before
   a redraw. This decision uses the current batch result. The separate wake
   latch may still be set if a received packet bypassed the previous wait.
2. Probe the completion state for notified devices and outstanding watchdogs.
   Acknowledge descriptors only after the owner has captured the result. Give
   each ready owner one bounded service turn before revisiting a busy owner.
3. Advance input, transport and application continuations. Batch display changes.
   If a command timer expires during dispatch or reaches the head and expires
   during device or desktop work, the executor can resume its owner once
   before the next direct transport turn. This extra poll is bounded so that
   a chain of short timers cannot starve packet processing. An immediate
   handoff consumes the wake latch. A deferred one keeps it until the next
   idle check.
   A worker processes at most one 1,024-sample batch before checking control and
   time again. Stop and control requests take precedence over another batch.
4. Recheck runnable work. A ready continuation, pending IRQ, ready descriptor
   or expired deadline skips the ordinary idle wait. Otherwise core 0 arms
   the earliest one-shot deadline and stays awake with interrupts enabled.
   It snapshots the timer IRQ count before checking the alarm. An interrupt
   during setup therefore ends the wait even if it arrives before the first
   iteration. Device notices coalesce until the next foreground turn.
   The loop reads only the volatile timer IRQ count and device event latch
   in RAM. It uses `PAUSE` unless a direct timer is queued. It never polls
   device registers or DMA rings. An unrelated interrupt never moves a deadline.
5. All online cores stay awake during normal operation. Between jobs the
   x64 worker checks its timer queue. With no deadline, it uses `PAUSE`
   between checks of one aligned cache line for commands and IRQ counts.
   Interrupts stay enabled. A release store publishes each request. Workers
   still notify core 0 on completion. The i686 and ARM64 foreground waits
   watch an IRQ counter in RAM, and ARM64 workers watch a request word.
   These active waits trade higher idle power for shorter dispatch latency.

## Reserving time for a foreground deadline

The outer executor checks the first timer before device work and again
before transport when it can resume a waiting command. A packet and redraw
turn on the 3050 previously overlapped deadlines by up to 7,340 ns. The
executor reserves 8,000 ns in TSC ticks. This is a measured scheduling
budget, independent of the timer period. The programmed deadline stays
unchanged. No timer can fire early.

At each turn boundary, the queue check and the decision to defer use
the same TSC sample. Device work and callbacks can change the deadline,
so their results require a fresh sample. A matching alarm skips the
preliminary clock read. Idle entry still checks the deadline with an ordered
read. Alarm programming publishes the original IRQ count last. An intervening
timer interrupt invalidates that cached alarm.

When less than a turn remains, the executor can postpone the packet, try
one interruptible wait and return to the top. An early interrupt leaves the
same absolute limit in force. A new timer cannot extend the deferral. The
executor honours earlier device, TCP and lease deadlines and never defers
with a borrowed receive buffer. A newly signalled USB event can stay queued
until the imminent timer. Known USB work, earlier host timeouts and earlier
key repeats still take precedence.
During ordinary idle even a single new USB interrupt ends the wait.

The USB dispatcher snapshots the shared IRQ count before draining the
controllers. A notification arriving during dispatch triggers another turn.
Only changes to topology deadlines or task ownership invalidate the cached
earliest USB deadline. Pending callbacks can run without scanning rings.
An interrupt-backed transfer waits for its notification or absolute timeout,
with a final check at the boundary. Every xHCI host needs an armed interrupt
route and a notified startup command. A failed host stays offline.
The I/O dispatcher folds each owner's requested delay into one wake
during its normal pass, so idle entry never walks the work list again.

Only an executor that can perform this wait enables early display yields.
It rechecks the next deadline before sampling status and before starting
a frame. Both steps can access hardware before the first drawing slice.
Deferred work keeps its pending flag. Resumed frames check at the next slice.
Offline rendering and borrowed I/O use the actual deadline. If the initial
timer check found no work, the dispatcher can take its one batch after a
device or frame step before admitting a packet.

The target for each foreground observation is below 1,000 ns. Count every
sample at or above that threshold and report skipped periods separately.
Also test with parked workers. Interrupt delivery, simultaneous deadlines
and long driver steps can exceed the target.

The fixed sequence avoids a general task scheduler. The local timer IRQ can
preempt a device IRQ. Device and worker notification handlers only latch work,
count and acknowledge interrupts. Foreground callbacks are cooperative. They
must return after one step, take no blocking lock and never enter a nested
dispatcher. Eight calls leave room for all current boot-core timers plus
concurrent completions. One slow callback can still delay other work.
The first due tick remains the scheduling target under overload. Equal deadlines
are FIFO within each mode. A direct IRQ can precede a deferred callback
with the same deadline. Periodic users skip missed periods or explicitly choose a new interval.

## Startup and idle

Native uses the [CPUID.15H clock ratio](https://cdrdv2-public.intel.com/874240/325462-090-sdm-vol-1-2abcd-3abcd-4.pdf#page=497)
when the CPU also reports a valid crystal frequency. Otherwise [calibration](../boot/x86/clock_calibration.h)
uses the ACPI PM timer on the x64 Limine path. The Dell development build
can also use EFI timestamps and a firmware timeout while loading resources.
After handoff, APIC calibration overlaps device discovery and the first frame.
Core 0 verifies interrupt delivery before storage startup, independently of
worker availability. It enables NVMe notifications after queue creation,
before reading the volumes. The APs start work while core 0 verifies delivery
of their test alarms.

Core 0 counts time awaiting an interrupt as logical idle time in `irq`
and the load charts. It remains active throughout the wait. The APERF/MPERF
clock sample and RAPL package energy include this interval. Use `sensors`
for average package power. Idle time cannot establish hardware sleep residency.

## Event delivery

An IRQ is a hint. The completion ring, request state or published reply is the
source of truth. Two interrupts may coalesce. One interrupt may cover many
completions. Consume only the owner's bounded share, then leave remaining work
runnable. A stale or duplicate notification is harmless. Do not allocate,
format text, run device callbacks or free a DMA buffer in an interrupt handler.

For compute jobs the boot CPU is the only command writer. It publishes a sequence
and an operation to the monitored cache line. The worker writes its result under
the existing odd/even sequence protocol, publishes the acknowledgement and
signals core 0. A reader validates both sequence reads and the command identity.
One job may be live on a worker. Busy submissions return busy. Stop supersedes
a job. A reply wake can be lost or coalesced, so the caller keeps the original
100 ms timeout and checks the reply before declaring failure. The first local
timer interrupt also signals core 0 during startup. Only a caller without an
expected reply, such as a reader of a partially published snapshot, requests
a 100 µs retry. A later check never postpones an earlier wake. The SSH command `irq` reports worker reply interrupts separately
from per-core timer interrupts. Lateness counters currently cover core 0.

## Adding a driver

For an independent worker queue, bind one [QueueOwner](owner.h) after
its DMA allocation, MSI-X route and local timer are ready. The binding
stays fixed until shutdown. The [mailbox producer](cpu/port.h) publishes
the prepared command and its per-queue ticket before waking the destination.
Several owners can bind to one worker. They share the wake vector and a
notification counter. Each retains a separate request, reply and alarm.
The worker scans the bindings only on a new request or local device interrupt.
A waiter checks its own ticket. A reply timeout leaves storage reserved.
The worker calls `step` on submission, a changed local IRQ
counter or a local one-shot deadline. Pending steps shorten the deadline.
The worker calls `finish` before publishing completion. The optional
`late_irq` callback can prove retirement after a timeout. Keep client
pointers and filesystem state out of the worker. See the [NVMe reader](../drivers/storage/nvme/reader.h).

A lost late interrupt permits one owner-side recheck per shutdown attempt.
Core 0 requests it through the mailbox. Only the owning worker reads the CQ.
It requires RDY alone before and after inspection, all expected tags and no
surplus entry. It never retries the command or overwrites the original result.
An uncertain drain cancels shutdown and keeps the DMA storage pinned.

For a driver running on the boot core, follow the shared wait protocol below.

1. Keep a persistent request record in the owning driver. The caller retains
   the ticket. Reserve the slot before notifying the device. If no slot is free,
   decline without modifying its descriptor or buffer.
2. Implement one `IoStep` function taking a context and an `Engine *`. Its
   input is the local TSC sample and the current maximum delay. Check readiness
   once. Return `IO_PENDING` after shortening the delay to any earlier timeout
   or retry. Return `IO_DONE`, `IO_TIMEOUT` or `IO_FAILED` for a final result.
3. Call `io_await` after submission. The step supplies the channel deadline.
   Use [`io_irq_probe`](io.h) for a single interrupt-driven probe. Pass the
   device counter and its [wake lane](interrupts/wake.h). The interrupt
   handler increments the counter and posts the lane bit. A shared vector
   posts every affected lane. The foreground takes the pending bits in one
   exchange, then resumes only their listeners. Keep the context alive
   through the final probe, including at the timeout boundary.
4. Use the same step for normal completion, missed-interrupt recovery and
   timeout. Never reissue an operation to check progress. Keep driver probes
   free of recursive calls to the desktop, transport client or filesystem.

Some hardware exposes only a status bit during ownership handoff, controller
reset or shutdown. Use bounded register checks there. Keep settling times,
USB media readiness retries and protocol deadlines separate from DMA completion.
For example, an AHCI reset can use `io_register`, while an issued command waits
on its vector and checks the slot one last time at its deadline.

The boot NVMe queue leases two independent groups of up to four 4 KiB pages for
contiguous workspace reads. One submission doorbell publishes the group.
Match the queue, phase and command ID for each completion, including across
wraparound. A command error still requires draining its siblings. A missing
or invalid completion quarantines the group. Writes, boot reads and EFI
partition access retain one command at a time. After the submission check, the owner
waits for a vector or its two-second deadline. A completion at the boundary wins.

## DMA transactions

Use a persistent 16-byte `EngineChannel` per independent operation or ring.
Call `channel_begin` once per generation. Use `channel_post_n` for additional
entries or `channel_enqueue` for an untimed stream. Publish ownership fields
and doorbells with `dma_publish32` or `dma_publish8` at the hardware-defined
point. Use `channel_arm` to refresh a live watchdog. A zero deadline denotes
an untimed stream. Only the foreground device owner transitions a request. Store its identity,
buffer lease and deadline in persistent owner storage before ringing the doorbell.
A request with an outstanding lease cannot be submitted again. A pending result
returns control to the engine. Other clients may continue. Only the owner may
consume a completion. Match controller, queue, hardware tag and phase, then check
the software generation before routing a result. Generation alone cannot
distinguish reused hardware tags. Drain or fence the old hardware queue first.

| State | Observation | Action |
| --- | --- | --- |
| Free | Accepted submission | Take the lease, assign a generation and enter pending |
| Pending | Matched completion, including at the deadline | Retire exactly the matched count. The last completion frees the channel |
| Pending | Timeout, cancellation or removal | Report once, hold lease and start a bounded abort or reset |
| Draining | Matched late completion | Retire without delivery. Keep the fence even at zero outstanding |
| Draining | Confirmed drain, stop, or controller reset | Call `channel_quiesce` to allow reuse |
| Draining | Recovery fails | Quarantine the storage and disable further submissions |
| Any | Wrong generation or duplicate | Ignore for this request |

Probe for real completion first on a timeout turn. Cancellation is serialized
with that probe. After cancellation wins, late success cannot replace it. The
client may drop its continuation after the terminal result. The driver retains
all device-visible storage until retirement. On disconnect detach client state.
Never retry a write solely because its interrupt was missed. On hot unplug stop
admission, invalidate handles, drain and retire before reusing the slot.

## Time and cost

Use 64-bit local TSC deadlines less than half a counter range away. Round relative
durations upward once. Zero is a valid queued timestamp. The older deadline fold
reserves zero for absent external hints. Count callback lateness at dispatch.
For each new driver choose a service limit from ring capacity and measured cost.
For a stream, remaining buffered frames divided by sample rate gives the time to
underrun. Subtract measured worst service and interrupt latency plus a safety margin.
If slack is exhausted, report the overrun and service or recover immediately.
The scheduler cannot guarantee uninterrupted execution.

Measure on the target with idle, sustained traffic, storage and audio separately
and together. Record requested tick, interrupt count, dispatch tick and completion
tick. Compare median, p99, maximum, skipped periods, underruns and timeouts against
the same workload. A host benchmark with simulated registers cannot establish
a physical interrupt bound.

Use `irq direct` to time a direct callback on core 0. Its first clock read
records entry. The console reports the deadline distribution across all
callbacks, the interrupt distribution for paired deliveries, and a
separate foreground count when dispatch won the race. If an IRQ starts
before the deadline and the deadline arrives during the batch, the
callback runs on time or later. Its original IRQ stamp counts as early
and is excluded from the paired distribution. The next one-shot is
submitted after the old node is retired.

Use `irq callback` for the same two measurements on deferred callbacks.
Deadline lateness covers every callback, including direct dispatch.
IRQ latency covers only callbacks with a matching timer timestamp.

During `irq callback` the boot core timestamps every local timer interrupt,
including interrupts during foreground work. It retains the latest stamp
and its sequence number. Each arm records the timer IRQ count. Each callback
falls into exactly one group.

| Counter | Timer IRQs between arming and callback entry |
| --- | --- |
| Paired | The latest timer IRQ has a stamp at or after the deadline. |
| Direct | No timer IRQ occurred. The foreground reached the deadline itself. |
| Early | The latest stamp precedes the deadline. It can belong to another timer. |
| Unstamped | The sequence mismatched or the stamp arrived after callback entry. |

A device interrupt alone does not increment the timer count. A skipped
period has no callback. Both the sum of the four groups and the number of
deadline samples must equal the callback count. Adding missed periods gives
1,000 per command. Finishing or cancelling the command disables tracing.

The SSH command `irq latency` requests 100 µs timer intervals for 100 ms.
It reports the median, p99 and maximum in TSC ticks and nanoseconds. During
`io test` the same probe runs alongside NVMe, USB and desktop work. Both use
up to 1,000 qualifying interrupts and share the existing jitter buffer.
The mixed test disarms its sampling alarm when the buffer fills, while
the read workload continues. The separate `irq` maximum labels the first
callback to set the current lateness record. This identifies the affected
callback. It cannot identify the source of the delay.

For these two idle probes, core 0 timestamps the first timer IRQ in each wait after
checking the measurement flag and saving two registers. The foreground
closes the sampling window and timestamps its return with interrupts
enabled. The interval includes instrumentation, interrupt
acknowledgement, return and any intervening handler work. A timer that
preempts a device handler during the wait also counts. The interval excludes
time before vector entry, including interrupt delivery. A device interrupt
alone contributes no sample. Outside a measurement the handler skips
the TSC read. Use `jitter` separately for deadline-to-observation lateness.
It converts the 1, 10 and 100 microsecond thresholds to ticks independently
at the start of each window. The 100 microsecond threshold matches the period
even when the clock has a fractional number of ticks per microsecond.

### Optional x64 INT8 benchmark

From `source`, build with `NATIVE_INT8=1 bash build.sh --dell-debug`.
Use the operator SSH console. Core 0 handles the system throughout.
Choose idle AVX2 workers. Ordinary builds omit the benchmark and its storage.

| Command | Effect |
|---|---|
| `int8 1`, `int8 2`, `int8 3`, `int8 12`, `int8 123` | Run the selected workers in parallel for eight one-second windows after one second of setup. |
| `int8` | Read the last sweep when all workers finish. Check for zero errors and eight complete windows. |
| `int8 soak` | Run packed 6×16 GEMM on workers 1–3 for 60 seconds. |
| `int8 log 1`, `int8 log 2`, `int8 log 3` | Read the named worker’s one-second samples after the sustained test. |
| `int8 post` | Dispatch three empty jobs. Repeat to read the previous launch in TSC ticks from one common post. |
| `int8 compare`, `int8 compare 1` | Compare signed and unsigned paths on workers 1–3 or on worker 1. Read with `int8` after eight seconds. |
| `int8 s8 soak`, `int8 u8 soak` | Run the matched signed or unsigned prepacked GEMM for 60 seconds. Read each log before starting the next test. |
| `infer`, `infer scalar` | Run a prepared 120 × 256 × 96 dense layer on cores 1–3 with automatic selection or scalar C. |
| `infer conv`, `infer depth`, `infer max`, `infer avg` | Run convolution, depthwise convolution, max pooling or average pooling on cores 1–3. Append ` c` to force scalar C. Each test uses 32 × 32 pixels, 32 channels, a 3 × 3 window, stride 1 and one pixel of padding. |
| `infer result` | After 8 warmups, read 101 submit-to-callback intervals in TSC ticks and the TSC frequency. Status zero with 109 completions means the final output passed the numerical check. |
| `infer trace` | Read the slowest submission and the last one overlapping SSH cleanup. Each row gives the 1-based sample, callback, start and finish for workers 1–3, peer release start, wipe start and wipe end. Times are TSC ticks from submission. A zero sample means no match. |

For a mixed workload, run `infer conv` and `infer avg c` before measuring `infer`.
Read `infer result` after each command. Keep fresh-boot dense timings separate
from mixed runs because earlier memory use can affect the result.

Use `core N stop` to cancel an `int8` worker. Inference owns its workers through completion. Discard incomplete runs. Scratch
pages are reclaimed after the workers finish, even if the console disconnects.
Each sweep needs 32 MiB of contiguous RAM per worker. The sustained test
needs only the matrices. Every worker checks both tile shapes and the
register and dot kernels against scalar C before measurement.

Phases 0–7 measure register arithmetic, signed byte dot products over
16 KiB, 128 KiB, 1 MiB and 32 MiB, prepacked 4×16 and 6×16 GEMM, then
6×16 GEMM including both input packing passes. Matrices use M=120,
N=96 and K=256. Each worker computes independent products with signed
INT8 inputs and INT32 outputs. One MAC counts as two operations.

For each phase, divide the sum of MACs by the elapsed seconds from
the earliest start to the latest end. Divide by 10⁹ for GMAC/s or
multiply by 2 × 10⁻¹² for TOPS. Start and end are TSC ticks. APERF
is a cycle delta. Divide it by the worker’s own elapsed seconds for
effective Hz. The last column is the hexadecimal thermal status sample.
Zero APERF and thermal fields indicate unavailable counters on unsupported
machines. All times include worker scheduling and interrupt overhead.

#### Comparing signed and unsigned kernels

The seven comparison windows are signed register, unsigned register,
signed 6×16, unsigned 4×16, unsigned 5×16, signed with packing and
unsigned with packing. The last two and the sustained runs use 6×16
for signed and 5×16 for unsigned. The original `int8 123` and `int8 soak`
retain their full signed range. The comparison uses the same deterministic
weights in both kernels, limited to −64 through 64. The unsigned input
is the signed input plus 128. Its rows already supply four adjacent bytes
per broadcast. Packing weights also computes −128 times each column sum
to initialise the INT32 accumulators. Only the packing-inclusive runs
charge the packers. Both GEMM outputs must match the signed scalar
reference exactly. Register tests measure raw products without a bias.

`VPMADDUBSW` saturates the sum of each adjacent pair before `VPMADDWD`
adds two words using multipliers of one. For independent activations in
[0, A], multiply the sum of positive weights in each pair by A and require
at most 32767. The corresponding sum of negative magnitudes times A must
be at most 32768. These conditions are necessary and sufficient because
each extreme is reached by setting only the corresponding activations to A.
Test pairs along K in each output column. With A=255 either sum may be
at most 128, so opposite-sign pairs can use the full signed range.
With arbitrary signed weights the largest safe A is 128. Restricting
weights to [−127, 127] allows A=129. For other shapes also bound the
INT32 partial sums including their bias. Use the signed path for unsafe pairs.

### Optional x64 path tracing

Build with `NATIVE_TRACE=1 bash build.sh --dell-debug` from `source`.
The regular build omits the probes, IRQ stamp, report commands and sample buffers.
On the diagnostic build use the existing operator SSH console.

| Command | Effect |
|---|---|
| `trace start` | Clear previous counts and collect elapsed time using ordered TSC reads. |
| `trace cycles` | Start a fresh run using APERF on supported CPUs for same-core spans. |
| `trace` | Show the current sample counts, median, p99 and maximum. |
| `trace stop` | Freeze and print the report. Repeat to read it again. |

Each row keeps the first 1,000 samples. The counter pair row measures the cost
of the probe itself. Values include probe overhead. IRQ, worker and timer rows
use elapsed nanoseconds. APERF runs omit IRQ pairing to avoid MSR reads in the
device interrupt. Unsupported cycle requests leave any active run intact.

* Run `io test` with idle NVMe and a mounted USB volume. The BSP records
  single-sector submission, validated completion and driver return. Its
  paired read callback consumes the IRQ stamp once. Ambiguous or missing
  stamps increase the unmatched count and stay out of the IRQ rows.
* Ping the wired address to time received ICMP frames through reply submission.
  Move the mouse to time queued input through the presentation call. Coalesced
  motion uses the latest queued position, and a frame uses the first consumed
  mouse event. Cable transit and physical display scanout are outside these spans.
* Start a worker job to measure posting through the worker's published start
  time. This requires aligned TSCs across cores. Backwards intervals are rejected.
* Timer rows use existing queue lateness stamps. Direct means IRQ delivery.
  Foreground includes direct jobs claimed before their IRQ. Use `irq direct`
  for direct callback entry measurements.

## Independent device work

Each [work record](work.h) belongs to one resource. The caller checks
`io_busy` before submission. Keep the record, context and DMA pages live
until the engine unlinks the record and publishes the result. Each pass
visits every linked record once and folds the individual wake deadlines
into the next alarm. A completion requests one immediate recheck so that
an earlier consumer can observe it before core 0 waits.

A resumable caller can queue a child. The dispatcher links new records after
the current pass and requests an immediate turn. The [paired read](../services/reports/io_test.h)
validates the NVMe signature before its DMA group becomes available again.
The parent waits for both devices even on USB failure. A waiter never
unlinks another live record from a traversal.

[Resumable stacks](task.h) preserve local variables across DMA, register,
timer and mutex waits. A FIFO handoff transfers ownership before waking
a waiter. Only the owning task can reenter a lock. Desktop startup and
file actions reuse one stack. The primary SSH connection has a separate
stack. Each xHCI controller owns a startup and topology task. Radio and
audio operations serialize access to their own hardware. Timer callbacks
cannot park or submit work.

Two authenticated console connections can progress in the same TCP
executor. The first authenticated channel owns the device commands and
file APIs. The second can read status and counters. A disconnect retains
the pinned buffers until the active callback returns. An interrupted
transfer can still leave a partial file. Verify its contents after reconnect.

## How a pending foreground call resumes

A ready request returns directly. A pending request leaves a small record on
the caller's stack. Core 0 switches to one 32 KiB stack reserved at startup.
The switch saves six SysV callee-saved registers and the stack pointer. The
foreground stack, DMA buffers and parked console session stay in place. All code
on this path uses the same floating-point control mode. Interrupt handlers do
not switch tasks. A stack marker is checked before the caller resumes.

Each turn samples the TSC, probes the active request once and dispatches due
timers even if the request just completed. If work remains, the engine services
independent events and combines the next retry, device watchdogs and timer
queue head into a one-shot deadline. A pending IRQ or batch of ready USB events
keeps the core runnable. Only the active owner consumes its completion ring.
The bridge accepts one non-reentrant foreground caller. Command waits inside
independent control tasks yield to their own task record.

Zero-initialize each [`IoWork`](work.h) before its first submission. The first
owner on an idle engine takes a direct slot. Concurrent owners use a
64-bucket index across submission, dispatch and sleep. A collision compares
the complete owner addresses within one bucket.
Moving a record between queues preserves its claim. Completion unlinks the
claim directly, so a finished record can be submitted again.

OHCI root port resets wait for a port change interrupt. External hubs use
their interrupt endpoint and keep sibling changes queued. A 100 ms deadline
bounds the wait. Connection debounce and post-reset recovery still use
one-shot timers.

A step with an exclusive completion calls [`io_listen(&wake)`](work.h)
before returning pending. The foreground calls `io_signal(&wake)` on
completion or cancellation. The engine unlinks that owner in constant
time. A deadline also unlinks the owner and gives it a final probe.
A time-only wait uses `io_listen(NULL)`. Each queue appends equal or
later deadlines in constant time. Earlier deadlines search from the head.
An unrelated wake checks only the head. Use `engine_until` for
an absolute deadline, including one that wraps to zero. Only optional
timers passed to `engine_due` treat zero as disabled. A step without an
exclusive wake source remains eligible on each turn. This also applies if
a second caller tries to listen on an occupied lane.

On PCs, the first two xHCI hosts have separate boot CPU vectors. Further
hosts share a third vector. The worker NVMe vector uses a separate CPU
interrupt table. Shared INTx lines still check each source before marking
its route. ARM maps each supported xHCI host to its own GIC interrupt.
A transfer completes only after the ring, endpoint and ticket match.

| Area | During a wait | Limit |
| --- | --- | --- |
| Timer queues | Up to eight due callbacks per turn on each CPU | Earlier deadlines can require a walk. Compare `irq callback` and `irq direct` on core 0 |
| Workers | Explicit core selection, local alarms and reply interrupts | A missing reply still needs a bounded timeout |
| NVMe | Two groups of up to four reads can complete out of order | An ordered writer or EFI request needs exclusive access |
| USB | Drain up to 32 events per host per pass. Rotate one topology action across hosts, slots and ports | One action can include multiple serial control transfers. Only confirmed Disable Slot releases pages |
| HD Audio | Check timers every 256 generated frames or 256 captured samples | The codec and stream teardown share one ownership lock |
| Wi-Fi | Desktop scan verification yields every 256 bytes, DMA preparation every 4 KiB | One owner consumes radio replies |
| Ethernet | Service the next TCP deadline and ready packets. Enable TX interrupts while waiting for a descriptor | TX credit waits for the interrupt or an existing protocol deadline |
| Desktop | Handle up to eight safe events in order and draw one frame from cached state | An action needing a device, file or command at the head of the queue defers later input |
| Files | Limit SFTP transfers to 32 KiB per turn and FAT seeks to 128 clusters per step. Give other work a turn after eight listing steps | Metadata changes share a volume window and NTFS uses one allocator |
| Read-only checks | Return to the SSH executor after a paired NVMe/USB read or a bounded exFAT audit step | The audit pins one mount and aborts on removal |

Continuous ready traffic also needs a service turn. Native reuses the NVMe
generation and USB storage command tag to run independent work every eight
single-page operations. Multi-page reads yield after the copy. A Wi-Fi command yields every 32
received notifications. Keyboard repeat tracks the earliest active deadline.
When the entropy source is busy, the console retains completed words and
retries on a timer for up to 10 ms. Failure leaves the listener disabled.

The desktop and the console own separate file and directory handles. Each
remote write validates the remaining range before writing a chunk. At chunk
boundaries the desktop can open unrelated files and directories on the same
FAT volume. Object locks protect aliases and active writers. The NTFS adapter
reserves each busy volume for one client. Eject, hot removal and shutdown
check both owners. Disconnect drops the remote handles.

The exFAT audit reads up to 64 bitmap sectors at a time. A walk keeps the
current chain, parent path, allocation bits and directory cursor across
turns. The final scan checks up to 1,024 words per turn. Failure, disconnect
and completion release the cursor. Partial scans never report orphan counts.
NTFS listings stop at one candidate or eight filtered names. Both clients
can resume after a skipped entry. The pinned libntfs build resumes at the
correct bit within the directory index bitmap byte.

With Realtek MSI active, a clear interrupt status and an empty receive ring
allow timer-only turns to skip link register reads. Each turn still checks
both DMA cursors and the network interrupt count. A blocked transmitter, new
packet, interrupt or expired lease ends this shortcut. Link changes use
the interrupt status bit. During traffic the driver also checks the PHY
speed after 100 ms. An idle link schedules no periodic PHY wake.
For a single ready RX descriptor with transmit credit and a valid PHY check,
the driver acknowledges RX only and flushes the posted write with the link
status read. Interrupt generation and both DMA cursors are checked again
before waiting. A queued burst keeps the coalesced RX notification.

The desktop processes at most eight input events per turn. Foreground
producers signal one pending word. Its four bytes hold redraw requests,
the current frame stage, input or navigation, and storage changes. An
empty word skips desktop dispatch. The renderer clears only the work it
consumes, so a workspace write during a frame survives presentation.
USB changes and local or remote workspace updates signal the same byte.
The desktop reads revisions when handling that notice. Revisions still
protect file operations against stale selections and concurrent edits.

On x86-64, input that cannot run while another task owns the desktop
remains queued until its owner releases it. The same readiness check
controls dispatch and idle. Periodic status and chart timers still post
updates. Only foreground code writes the word, including when handling
an interrupt notification. Drivers never render from an IRQ handler.

Before drawing or resuming a frame, the desktop snapshots the interrupt counters and checks
the earliest queued deadline. A deadline that already passed defers the
slice. The renderer checks for interrupts between construction steps, including
each icon, window frame and application row or chart. During presentation it checks after
each strip of up to 256 pixels and at the end of a row. On a change it saves
the region, row and column, returns to the dispatcher and later resumes the
same two immutable scene lists. New invalidations carry over to the next frame.
When a suspended UI action resumes, it can discard unsubmitted preparation
before modifying window order. A frame already submitting pixels must finish.
The front list changes only after the last row. The menu and initial boot frames
still run in a single pass. An unfinished desktop frame keeps the dispatcher runnable.

On i686 and Pi 4, the foreground records the interrupt count before servicing
devices and checks it again with interrupts masked before idle. An interrupt
during a turn gets another pass even if its device queue was already serviced.

## Remaining limits

A parked call retains its stack and device buffers. Work that needs the
same lock or device waits in order. Core 0 keeps its native interrupt
handlers installed across live boot-variable calls. The timer can interrupt a
device handler while firmware allows interrupts. Foreground callbacks resume
after the service returns. A service can mask interrupts or enter system
management mode. Its duration has no software deadline. Normal clock reads
use the startup sample and elapsed TSC ticks.

The power task posts a single request after NVMe acknowledges shutdown.
The foreground consumes it after the task exits. A returned ACPI reset
arms an independent 500 ms deadline. A returned UEFI shutdown fails immediately.
The engine cannot run once hardware actually resets or powers off.

Operations that stay in CPU code between checkpoints run cooperatively. If the first interrupt has not arrived,
core 0 checks for it for up to 100 ms. Without a verified alarm the engine
returns to event dispatch after each `PAUSE`. Hardware
recovery can require timed probes even with a reliable alarm. Neither callback
latency nor time to completion has a hard real-time guarantee.

## Code map and checks

Paths are relative to `source`.

| Contract | Implementation | Verification |
| --- | --- | --- |
| Deadline order, fair batches, wrap and cancellation | `core/timers/queue.h`, `core/timers/timer.h` | `tests/timers/timer_test.c`, `tests/timers/alarm_test.c` |
| Worker-local scheduling and publication | `core/cpu/worker.c`, `core/cpu/speed.S`, `core/cpu/mailbox.h` | `tests/cpu/worker_test.c`, `tests/cpu/mailbox_test.c` |
| Worker DMA, local IRQ, admission and retirement | `core/owner.h`, `core/cpu/port.h`, `drivers/storage/nvme/reader.h`, `drivers/storage/nvme/owners.h` | `tests/cpu/port_test.c`, `tests/cpu/owner_test.c`, `tests/storage/nvme_setup_test.c`, `tests/vm/owner.h` |
| Channel batches, late retirement and DMA32 memory | `core/dma.h`, `core/memory/dma_pages.h` | `tests/core/channel_test.c`, `tests/memory/dma_pages_test.c` |
| Deadline fold, completion and quarantine | `core/engine.h`, `core/io.h`, `core/dma.h`, `drivers/storage/nvme/controller.h` | `tests/core/io_test.c` |
| Call suspension and stack lifetime | `core/continuation.h`, `core/reactor.h`, `boot/x86/stack.S` | `tests/vm/boot.h`, `services/console/check-dual.sh` |
| IRQ delivery and independent device progress | `core/interrupts/irq.S`, `core/devices.h`, `core/dispatch.h` | `tests/vm/boot.h`, `services/console/check.sh` |
| Input during storage waits | `ui/input/progress.h`, `ui/desktop/shell.h` | `tests/ui/progress_test.c`, `tests/vm/boot.h` |
| TCP wake and file batching | `drivers/network/ethernet/events.h`, `network/transport.c` | `tests/network/ring_test.c`, `services/console/check-dual.sh` |

On x86-64 the queue is 56 bytes, each timer 40 bytes and a DMA channel 16 bytes.
The worker timer queue, mailbox and FIR history fit in each existing 4 KiB
startup page. Drivers supply their permanent queue owner records separately. The design adds no per-event heap allocation and no periodic scheduling tick.

## Hardware references

- NVMe completion identity and phase follow the [NVM Express Base Specification 2.2](https://nvmexpress.org/wp-content/uploads/NVM-Express-Base-Specification-Revision-2.2-2025.03.11-Ratified.pdf#page=159).
- Endpoint teardown uses sections 4.6.4 and 4.6.9 of [xHCI 1.2b](https://cdrdv2-public.intel.com/625472/625472_xHCI_Rev1_2b.pdf#page=96).
- Stream position and playback completion follow the [HD Audio specification](https://www.intel.com/content/dam/www/public/us/en/documents/product-specifications/high-definition-audio-specification.pdf#page=48). Surface retirement uses the [Skylake display reference](https://cdrdv2-public.intel.com/685893/intel-gfx-prm-osrc-skl-vol12-display.pdf#page=183).
- Reference implementations for [Realtek TX reclamation](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/realtek/r8169_main.c#L4265-L4307) and [Intel wireless scheduler completions](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/tx.c#L1551-L1601) cover the supported single-ring and non-aggregated paths.
