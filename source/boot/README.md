# Boot paths

For the PC ISO, start in [multiboot](multiboot/README.md). Limine uses the same [menu](multiboot/limine.conf) on BIOS and UEFI. The [media builder](../media/universal.sh) adds the other modes.

| Target | Entry point | What starts |
| --- | --- | --- |
| PC Live or installed | [Multiboot2](multiboot/entry.S) | [x86-64](multiboot/live64.h) or [i686](multiboot/live32.c) desktop |
| Pi 4 | [U-Boot menu](pi/menu.cmd) on the ISO, [shared ARM64 entry](arm64/entry.S) on an installed drive | [Pi 4 desktop](pi/README.md) |
| Debug or Install | [Media tools](../media/README.md) | Temporary Linux host for the VM or installer |
| Dell development build | [Standalone EFI entry](efi/entry.h) | NativeOS after `ExitBootServices()` |

The [ARM64 runtime](arm64/README.md) owns CPU startup, timers, workers and the desktop. [Pi 4](pi/board.c) supplies board discovery and controller bindings.

The [Dell launcher](efi/menu/menu.c) and [recovery utility](efi/recovery/rescue.c) share [Windows boot discovery](efi/windows.h). Both are optional. See the [Dell build instructions](../../GUIDE.md#dell-debug-profile).

[Disk planning](disk/plan.h) is shared with the installer. [Startup](start.h) handles the x86-64 handoff to the runtime.
