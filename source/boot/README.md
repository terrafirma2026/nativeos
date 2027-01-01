# Boot paths

Start with the CPU architecture. Board ports live in [boards](../boards), reusable hardware drivers in [drivers](../drivers) and ISO assembly in [media](../media/universal.sh).

| Architecture | Boot path | Entry point |
| --- | --- | --- |
| x86, BIOS or UEFI | Limine starts the Live or installed desktop from the [same menu](x86/multiboot/limine.conf). | [Multiboot2](x86/multiboot/entry.S) selects [i686](x86/multiboot/live32.c) or [x86-64](x86/multiboot/live64.h). |
| x86-64, Dell development | The optional [EFI launcher](x86/efi/menu/menu.c) and [recovery utility](x86/efi/recovery/rescue.c) share [Windows boot discovery](x86/efi/windows.h). | [EFI entry](x86/efi/entry.h) exits boot services before [startup](x86/start.h). |
| ARM64, Raspberry Pi 4 | [U-Boot](../boards/raspberry-pi-4/menu.cmd) selects a mode on the ISO. Installed firmware loads the desktop directly. | [ARM64 entry](arm64/entry.S) starts the [shared runtime](arm64/README.md) with [Pi 4 bindings](../boards/raspberry-pi-4/board.c). |
| ARM64, Orange Pi 5 Plus | Existing U-Boot reads [boot.scr](../boards/orange-pi-5-plus/boot.cmd) from the shared FAT partition. | [RK3588 bindings](../boards/orange-pi-5-plus/board.c) launch Live or the installed ARM64 desktop. Install runs a temporary Rockchip Linux host. |

[Debug and Install](../media/README.md) use temporary Linux hosts. [Disk planning](disk/plan.h) is shared across targets.
