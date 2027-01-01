# NativeOS

NativeOS is a bare-metal desktop for **32-bit and 64-bit x86 PCs** and **ARM64 boards**. PCs boot through BIOS or UEFI. After the bootloader hands over control, NativeOS runs its own drivers, event loop and window system directly on the hardware.

[Desktop tour](https://terrafirma2026.github.io/nativeos/#desktop) · [Installation guide](https://terrafirma2026.github.io/nativeos/install.html) · [Source map](source/README.md) · [Drivers](source/drivers/README.md) · [ARM64](source/boot/arm64/) · [Roadmap](source/sdk/README.md#stage-checklist)

<p align="center">
  <a href="docs/assets/task-manager.webp"><img src="docs/assets/task-manager.webp" width="560" alt="NativeOS desktop with Task Manager showing open apps and CPU use"></a>
</p>

## What NativeOS does differently

NativeOS runs **[one cooperative event loop per active core](source/core/ENGINE.md#one-foreground-turn)**. On x86-64, a file operation on core 0 can start a disk read and yield. The same loop can [handle mouse movement](source/ui/input/progress.h) while the drive works, then resume the file operation when the data arrives. Each handler must return or yield promptly so the next one can run.

Each hardware queue belongs to one core. On x86-64, [a worker can finish an NVMe read](source/core/ENGINE.md#choosing-a-workspace-reader) while core 0 redraws a window.

- **[Linux](https://man7.org/linux/man-pages/man7/sched.7.html)** runs app event loops on threads. The kernel chooses which thread runs next based on scheduling policy and priority.
- **[Windows](https://learn.microsoft.com/en-us/windows/win32/procthread/scheduling-priorities)** schedules threads by priority. A higher-priority thread can interrupt the thread running an app's event loop.
- **[MIT Exokernel](https://pdos.csail.mit.edu/6.828/2019/readings/engler95exokernel.pdf)** protects hardware resources and lets application libraries manage them through their own file systems or network stacks.

## Timer performance

On a **Dell OptiPlex 3050** (Core i5-6500T), NativeOS delivered **all 1.2 million direct timer callbacks** across two runs. Core 0 handled timers spaced 100 µs apart.

| Run | Callbacks | Deadline to callback | IRQ timestamp to callback |
|---|---:|---:|---:|
| Worker cores idle | 1,000,000 | **176 ns** | **21 ns** |
| Three other cores busy | 200,000 | **199 ns** | **24 ns** |

We grouped callbacks in batches of 1,000 and report the median of the batch medians. [View the timing chart](https://terrafirma2026.github.io/nativeos/#why) · [View the data (CSV)](docs/assets/timing.csv)

## Boot NativeOS

[Build NativeOS.iso](GUIDE.md#build-nativeosiso) once for PCs and ARM64 boards.

**[Orange Pi 5 Plus](source/boards/orange-pi-5-plus/)** uses existing U-Boot for Live or [installation to NVMe, eMMC, microSD or USB](https://terrafirma2026.github.io/nativeos/install.html#orange). The installer and persistent workspace have run on virtual ARM hardware. Physical boot is untested.

**Pi 4** offers Live, Debug and Install on the same image. [Pi installation](https://terrafirma2026.github.io/nativeos/install.html#pi4) uses a second microSD card or USB drive and **erases that destination**. Physical boot still needs a board test.

**On PCs** the bootloader selects the desktop for your CPU. Even a PC with 32-bit UEFI can run the 64-bit desktop.

The PC menu starts **NativeOS Live** after five seconds. Use the arrow keys and Enter to choose another mode. UEFI needs Secure Boot off. [Try it in QEMU](GUIDE.md#try-the-desktop-in-qemu) without changing your firmware settings.

**Live** keeps the workspace in 32 MiB of RAM. Files disappear at shutdown. Install to NVMe or direct SATA AHCI to keep them across boots. Choose **Debug** to try the matching 32-bit or 64-bit desktop in a virtual machine. Only Debug and Install load Linux from the ISO.

[One installer](https://terrafirma2026.github.io/nativeos/install.html) supports shared GPT disks and, on BIOS, primary MBR partitions. It can shrink eligible volumes, install, update and roll back. UEFI can add NativeOS to the firmware boot menu. A UEFI USB installation uses a temporary workspace.

**Install on PC or Pi 4** with `d`, then choose a drive. Press `f` to dedicate it and enter a size in MiB or press `a` for all available space. Confirming `ERASE` deletes every partition on the selected drive. To keep partitions on a supported PC drive, choose `k` instead.

Back up your files and recovery keys before changing partitions.

## Desktop

Press the **Windows key** for Start, **F8** for Computer, **F7** for Notepad or **Ctrl+Shift+Esc** for Task Manager. Both PC builds support PS/2 and xHCI USB keyboards and mice.

The **i686** desktop runs on one core. Both PC builds share USB storage, audio and network drivers. SSH, SFTP, TinyCC and loadable x64 drivers require x86-64. See the [hardware requirements](source/boot/x86/multiboot/README.md#hardware-and-input) before installing.

On **x86-64**, you can [write and run C in Notepad](source/dev/README.md#a-window-in-c) and [assign jobs to worker cores](source/core/ENGINE.md).
