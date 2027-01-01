# NativeOS.iso

**Raspberry Pi 4 Model B** offers ARM64 Live, Debug and Install on the same image. See [Pi 4 instructions](../../../boards/raspberry-pi-4/README.md) or /pi4/README.md on the ISO. The [Orange Pi 5 Plus](../../../boards/orange-pi-5-plus/README.md) uses existing RK3588 U-Boot for Live and Install to NVMe, eMMC, microSD or USB. Physical ARM boot is untested.

## BIOS and UEFI

One Limine menu supports BIOS, IA32 UEFI and x64 UEFI. Use the arrow keys
and Enter. **NativeOS Live** starts after five seconds. A 64-bit CPU runs
the x86-64 desktop even with 32-bit firmware. Debug follows the same rule.
On 32-bit-only CPUs both modes run the i686 desktop. Secure Boot must be off.

## Installed layout

Limine starts the same Multiboot2 desktop from the ISO and the installed
partition. Choose **Install and maintenance** to run the shared
[installer](../../../media/README.md#install-to-a-drive). Press **d** for free
space or to shrink an eligible partition, **p** for partition changes,
**a** for a signed update or **r** for rollback. Linux stays on the ISO.

| Firmware | Bootstrap | Additional options |
| --- | --- | --- |
| BIOS | Limine in the MBR | GPT boot partition or free space immediately after the MBR |
| IA32 UEFI | `EFI/BOOT/BOOTIA32.EFI` | Prepared partition, firmware registration |
| x64 UEFI | `EFI/BOOT/BOOTX64.EFI` | Prepared partition, firmware registration |

Existing standard GPT disks can be shared. On an unpartitioned disk the
installer checks for data before initializing GPT. BIOS on GPT needs two
free entries, unused boot code and an empty gap before the first MiB.

BIOS can also share an existing primary MBR disk with 512-byte sectors.
Leave one free primary entry and sectors 1–62 empty. The installer preserves
the disk ID and partition flags. **BOOT** authorizes replacing the previous
bootstrap. The menu can chainload the existing active partition by number.
Extended, logical, hybrid and Windows dynamic disks are unsupported.

The FAT32 partition contains both ELFs under `/boot`, a Limine menu,
the controller and partition binding, and `/workspace`. Keep the drive on
its original controller and port. NativeOS checks the binding, partition map,
partition range and FAT serial before mounting the workspace. UEFI USB
installations use a temporary RAM workspace. [Update and recovery](../../../media/updates.md)
use the same two desktop slots on all three boot paths.

## Hardware and input

Limine ends boot services and hands Native a Multiboot2 memory map, ACPI
tables, a 32-bit RGB framebuffer and the Live assets. The x86-64 build maps
the framebuffer at its reported physical address, including above 4 GiB.
On i686 the whole framebuffer must fit below 4 GiB. Both builds use the
reported row pitch and display dimensions at 100%. The Live FAT16 workspace
occupies 32 MiB of RAM and clears at shutdown.

Both builds share PCI discovery, xHCI rings, hub enumeration, HID descriptors,
boot keyboard and mouse protocols, device events and the PS/2 decoder.
USB and PS/2 can coexist. Each device feeds the desktop independently.
The driver uses USB interrupts for input. PS/2 uses the PIC on i686 and
MADT routes through the I/O APIC on x64. USB works without an i8042.
Only xHCI is implemented for USB. EHCI, OHCI and UHCI require other drivers.

### Shared drivers

Both targets compile the same storage, xHCI, audio and network controllers.
[Driver binding](../../../drivers/bind.h) handles probe, attachment and shutdown.
[The build](../../../drivers/build.sh) compiles separate object files for each CPU.
Device Manager reads the same binding state on both.

| Subsystem | Shared support |
| --- | --- |
| Storage | AHCI and NVMe boot volumes, USB mass storage with FAT, exFAT or NTFS |
| Audio | Intel HDA and compatible USB audio devices |
| Wired | RTL8168H and VirtIO net (modern or transitional PCI with modern capabilities), DHCP, ARP and ICMP |
| Wireless | Intel 8265 and supported QuZ variants, with matching firmware and CPU entropy support |

The i686 desktop runs on the boot CPU with a TSC, PIT and PIC. PCI drivers
need ACPI, a local APIC, addressable BARs below 4 GiB and direct DMA. xHCI
needs MSI or MSI-X. Devices requiring write-back DMA also need a usable
MTRR map. i686 skips PCI DMA when firmware advertises DMAR or IVRS.
SSH, SFTP, TinyCC and loadable x64 drivers still require the x86-64 desktop.

QEMU exercises VirtIO DHCP, USB input, FAT and NTFS mounts and USB audio
registration on both targets. Physical NICs, Wi-Fi association and sound
playback require hardware testing.

## Reproduce

Follow the [build guide](../../../../GUIDE.md#build-nativeosiso) to prepare
Limine, both Linux build roots and the x86 compilers. From source run

~~~sh
bash build.sh
python3 media/check-universal.py build/NativeOS.iso
~~~

The tests require QEMU x86 system emulation, Pillow, dosfstools, mtools, sfdisk, e2fsprogs, ntfs-3g and OVMF for each
firmware width. Set OVMF32 and OVMF to the prefixes preceding
_CODE_4M.fd and _VARS_4M.fd if they differ from the defaults in /usr/share/OVMF.
Live tests use read-only boot media. Device tests attach disposable USB images and an isolated QEMU network. Installer tests use disposable raw disks,
save a Notepad document, boot again without the ISO and edit the saved file.
Each guest gets a private variable store. Screenshots and logs go to
build/iso-tests. No physical disk is attached.
