# Stage 3 · Native application loading

Press **F3**, type `app c` and press Enter. Choose **Run → Run x86-64** in Notepad. **Ten ticks** opens in a standard desktop window. Space pauses or resumes, Enter restarts and Esc closes it. The sample stays in Notepad for editing. To save the executable, use **Run → Build .nx64...** and choose a new path. Open the saved file in Files and confirm **Run**, or use `app run /workspace/Documents/Ticks.nx64` in Console.

The development image is experimental. Use trusted inputs in a disposable UEFI VM. Local NX64 programs, installed Store windows and installed drivers all run as trusted ring-0 kernel code with direct access to host memory. QEMU tests cover application launch, mailbox replies, C windows and driver execution. A fault or loop in any of them can stop or corrupt the machine; these functional tests do not establish security against untrusted programs.

## What runs where

| Program | Entry | Lifetime |
| --- | --- | --- |
| Local NX64 | A flat x86-64 image built by [TinyCC](../../dev/tiny/README.md) | Return an integer to Console or Notepad, or request a window via [native.h](../../dev/tiny/include/native.h) |
| Installed Elapsed | The reviewed text section of a pinned ELF object | One allocation per window, including across updates or removal |
| Built-in Elapsed | Linked desktop code | Used when no package is installed |
| NAPP | Bounded [text interpreter](../napp.h) | Shares one local window slot with NX64 |
| [Installed PCI driver](../../drivers/modules/README.md) | Trusted ring-0 NX64 image using the NRD1 driver protocol | One instance per matched function until unload or shutdown |
| HDA filter | Signed [audio instructions](../../drivers/audio/README.md) | Matched to the installed driver and copied for a single preview |

The application loader has no path for general ELF, PE or kernel modules. Its entry points are local desktop actions. A stored file never starts just because the folder was opened. Local `.nx64` programs, installed Store windows and `driver load` images all execute at CPL0, so only use trusted code.

## Memory and scheduling

All online CPUs use the same identity map after startup. Native admits conventional write-back memory to the page allocator. It keeps firmware reservations and GPU apertures separate. On machines with verified memory types, the boot CPU can combine contiguous, identically mapped RAM into 2 MiB or 1 GiB pages before waking workers.

TinyCC emits relocatable NX64 images. The loader resolves their pointers once in allocated RAM. NX64 programs and drivers use [a private stack](transition.S). The pinned Store timer uses the same typed C callback, foreground stack and instance state as the built-in timer. Neither path switches CR3 or invalidates pages. A driver's scratch page follows its data.

Native accepts only relocatable NXR1 payloads. Rebuild older programs and drivers from source in Notepad. Boot makes all eligible conventional RAM available to the allocator, including the 196 KiB formerly reserved for fixed-address images.

| Shared map allocation | Small Store window | Local program |
| --- | ---: | ---: |
| Code | 1 | 16 |
| Data | 0 | 16 |
| Stack | 0 | 16 |
| Total at 4 KiB per page | 4 KiB | 192 KiB |

These are allocations while running. Shared runtime code, descriptors, compiler memory, temporary file buffers and UI state are additional. Close cancels the alarm and returns the pages. No EFI executable pages are reserved for downloaded programs.

NX64 applications and installed drivers use the same ring-0 runtime. The [runtime](runtime.h) calls the image through [transition.S](transition.S) on core 0 with interrupts enabled. There is no user-mode transition, time slice, execution budget or fault recovery. A long-running or faulty image runs until it returns and can stop or corrupt the machine, like any ring-0 kernel code.

## Mailboxes and replies

The host uses mailbox offsets within the allocation, never app-controlled pointers, and checks the reply after the image returns. [Installed Elapsed](../elapsed.h) receives checked text and alarm callbacks through the ABI 1.0 service table. [Local windows](local.h) publish printable text, progress, an optional alarm and eight state words through the NW1 mailbox. Their input events come from the existing local window queue. The first event runs in the launching task; later events use the same key FIFO, alarm, render snapshot and close path as the interpreter.

## Test the boundary

From `source`, run `bash check.sh` for the host checks and `bash check-storage.sh` for the disposable UEFI test. The [VM program tests](../../tests/vm/nx64.h) check CPL0 execution, fresh per-launch data, the output mailbox and relaunch. The [VM driver checks](../../tests/vm/modules.h) build and install ring-0 driver examples, check registers on two emulated EDU devices, then replace and unload the drivers. [Compiler integration](../../tests/vm/nxcompile.h) builds a file in Notepad, launches it from the workspace and checks a C window against another running timer. The [media test](../../media/check.py) captures the desktop through normal keyboard actions.
