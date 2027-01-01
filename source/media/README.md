# Install NativeOS

The [Orange Pi 5 Plus port](../boards/orange-pi-5-plus/README.md) supports Live and installation to NVMe, eMMC, microSD or USB through existing RK3588 U-Boot. Both boards share an ARM64 installer filesystem and use separate host kernels. The [Pi 4 port](../boards/raspberry-pi-4/README.md) shares this image. It offers Live, Debug and a whole-drive installer for microSD or USB. The partition planner below applies to PCs only. The pi4 directory on the ISO includes a host-side card builder and VM launcher.

BIOS, IA32 UEFI and x64 UEFI use one [Limine boot layout](../boot/x86/multiboot/README.md)
and the same partition planner.

Use the arrow keys and Enter. NativeOS Live starts after five seconds.

| Menu entry | Result |
| --- | --- |
| NativeOS Live | Run the desktop directly on the hardware with a temporary RAM workspace. |
| Debug | Boot a temporary Linux host and open NativeOS in a VM. |
| Install and maintenance | Install, manage partitions, register a boot entry, update or roll back. |

## Debug

Use at least 2 GiB of RAM. Debug selects the host and guest by CPU.
32-bit-only PCs run i686 on one virtual core. A 64-bit CPU runs x86-64
even with 32-bit firmware. The Linux host uses the firmware framebuffer,
BusyBox, Xorg and QEMU. It selects KVM when available and software emulation
otherwise. The host passes the framebuffer dimensions to the guest as its
preferred display mode. If guest firmware cannot use that mode, it chooses
a supported resolution. Software emulation is slower, especially inside another VM.
The taskbar says **Debug / RAM**. Press the Windows key for Start.
Shutting down the guest also powers off the temporary host. If the local
display server cannot start, the VM continues with boot messages on the
console. This mode has no interactive desktop on the monitor.

The host loads a selection of Linux drivers including Intel and Realtek
Ethernet, USB HID and HDA. Device discovery runs on every boot. Missing
network, audio or input devices do not block Debug. Wired links request
DHCP in the background. For a
supported Intel Wi-Fi adapter, press Ctrl+Alt+F2 and enter a WPA2 network
name and passphrase on the local console. Alt+F1 returns to the desktop.
The host keeps its Wi-Fi settings in RAM. Hotkeys can be intercepted by
an outer VM. The packaged Intel firmware covers 8265 and QuZ JF/HR.

NativeOS sees a virtual display, xHCI keyboard and mouse, Intel HDA,
a temporary NVMe disk and a VirtIO Ethernet adapter. User-mode NAT uses
the Linux connection. A guest lease alone does not confirm internet access.
No incoming ports are forwarded. Debug attaches no host disks or physical
PCI devices. Limine starts the matching Live desktop from a read-only guest
image, skipping the outer menu. Host packages and the VM stay off installed drives.

Use NativeOS Live to check physical drivers and measure hardware latency.
Debug can test the desktop and virtual drivers even if NativeOS lacks a
driver for a particular physical adapter.

## Install to a drive

**Back up your files to another drive and check that you can restore them.**
Use reliable power. Losing power during partition or filesystem changes
can cause data loss. Keep your [BitLocker recovery key](https://learn.microsoft.com/en-us/windows/security/operating-system-security/data-protection/bitlocker/recovery-overview)
available before changing how Windows starts. Firmware or boot changes
can trigger recovery.

Choosing Install in Limine starts a temporary Linux host. It uses the local
console without launching a VM or configuring networking. The host stays on the ISO.

To dedicate a drive on PC or Pi 4, press **d**, select the drive and press **f**.
Type a size in MiB or press **a** to use all space after boot and partition metadata.
A smaller size leaves the remainder unallocated. **ERASE** removes every partition
on that drive, even when you select a smaller size. This is a quick format.

To install alongside another system on a supported PC drive, follow these steps.

1. Choose **Install and maintenance**, press **d**, choose the drive and press **k**. Check the
   device path, capacity, partition layout and serial when shown.
   The installer detects logical sectors of 512, 1024,
   2048 or 4096 bytes. It excludes the boot source and read-only disks.
   Press **r** to refresh. On USB targets marked **RAM workspace**,
   boot files persist but workspace changes clear at shutdown.
2. Review the partition list and choose where to install. Use unallocated
   space when available. On a blank drive the installer checks every sector
   for zeros before creating a [GPT](https://uefi.org/specs/UEFI/2.10/05_GUID_Partition_Table_Format.html).
   An existing GPT disk needs matching primary and backup tables with 128
   entries of 128 bytes and an unused entry. BIOS needs a second free
   entry, an unused alignment gap before the first MiB, and no existing
   MBR boot code. On an existing MBR disk see the BIOS instructions below.
   A supported FAT32 data
   partition can also be shortened from the end if its last clusters
   are free. Its start and files stay in place. For NTFS and ext4,
   follow the separate shrink confirmation below.
3. Enter a whole number of MiB or press Enter for the suggestion.
   The minimum is 64, 65, 130 or 260 MiB respectively for the sector
   sizes above, so the partition can hold enough FAT32 clusters. Check the
   device path, new partition GUID and number, size, first
   and last sector (LBA). For NTFS and ext4 check the original and new
   end sectors and the unchanged start. **Esc cancels before saving.**
4. Type **INSTALL** to use free space or a blank drive, or **RESIZE** to
   shorten FAT32 and install. The last letter confirms the operation.
   The installer rechecks the plan, saves and reads back the partition
   changes, then formats only the new EFI System Partition as FAT32.
   It verifies the installed files and refreshed layout. Keep power
   connected until it finishes.

If saving fails, read the reported status. Where safe the installer
tries to restore the original partition metadata. This cannot recover
lost files. If the state is uncertain or power was interrupted, stop
and inspect both the partition table and filesystem before retrying.

### Manage partitions and boot entries

From the ISO, choose **Install and maintenance**, then press **p**. Choose the drive and partition.
Use **s** to shrink or grow an eligible FAT32 Basic Data partition.
The allowed range respects allocated clusters, the existing FAT capacity
and the start of the next partition. The filesystem stays at the same
starting sector. Type **RESIZE** to confirm. To delete an unprotected
partition entry, press **d** and check the partition GUID. Typing **DELETE**
makes its files inaccessible and may prevent an installed system from
booting. Esc cancels before the change. Restart after a confirmed edit.

On UEFI, choose **Install and maintenance**, then press **e** to register an existing NativeOS installation.
Select its partition, check the GUID and type **BOOT**. The installer
verifies the files and appends a missing entry without changing the
default or duplicating an existing matching entry.

### If you need space from NTFS or ext4

Choose **Install and maintenance**, then press **d** on this ISO. Choose a supported NTFS or ext4
partition and enter the size to release for NativeOS. Review the [resize
requirements](partition/README.md) before typing **SHRINK**. After verification,
type **INSTALL** to use the new gap without rebooting. If verification fails,
stop and inspect the disk. Let the scheduled NTFS check finish the next time
Windows starts. For encrypted volumes use the original system's tools.

### If you already prepared an empty partition

On UEFI, choose **Install and maintenance**, then press **i** for an existing dedicated, empty FAT32 EFI System Partition
labelled `NATIVEOS` with two FATs and the minimum size shown above. Check the drive,
partition number and GUID, then type **INSTALL**. This path copies files
without repartitioning or formatting. Never relabel the Windows EFI
partition. Inspect any incomplete copy before retrying.

## Start the installed system

On GPT, BIOS writes Limine to unused MBR boot space and a new BIOS boot partition.
On an existing MBR disk, **BOOT** authorizes replacing the bootstrap. Keep
one free primary slot and sectors 1–62 empty. Only 512-byte sectors are
supported for MBR. The installer saves the previous sector in `/boot/original.mbr`.
It contains the **old partition table**. Never write it back over a resized disk.
Limine can start the previously active partition if it has a boot sector.
A boot manager that depends on the original MBR code may require recovery.
Remove the ISO and restart. On UEFI, after verification, press **b** and type **BOOT** to register NativeOS
in the [UEFI boot manager](https://uefi.org/specs/UEFI/2.10/03_Boot_Manager.html),
or press Esc to skip. A new entry goes **last**. Existing entries keep
their order. Remove the media and restart. After partition changes,
press **r** at the restart prompt to refresh firmware's view of the disk.
Choose NativeOS from the firmware boot menu. If necessary, select
`\EFI\BOOT\BOOTX64.EFI` or `\EFI\BOOT\BOOTIA32.EFI` on the new partition. To start NativeOS by
default, make it first in firmware setup.

When installation finds one Windows Boot Manager on an eligible internal
EFI partition, Limine offers Windows for two seconds. Use the arrow keys
and Enter. Otherwise use the firmware boot menu. Windows files stay in place.

On NVMe and direct SATA AHCI, files persist in `/workspace` on the dedicated partition.
The installation records the partition GUID, geometry, FAT serial and
storage binding.

## NativeOS Live

The desktop, files, settings and optional apps use a 32 MiB RAM volume.
Changes disappear at power off. Live mode has no SSH keys or writable
internal drive. USB data media mount read-only. Use an xHCI keyboard and
a firmware graphics framebuffer. Networking is optional.

Open Start and choose Store. Press I to install the selected app. Press
Enter to open it. Counter opens a copy in Notepad. F5 runs its C subset.

TinyCC comes installed in a fresh workspace. Select TinyCC in Store and
press Enter to open Notepad, Delete to remove the compiler or I to reinstall
it offline from the EFI image. Console also accepts `store remove tinycc`
and `store install tinycc`. Only installed systems keep that choice across
restarts.

Run > Run with TinyCC compiles and executes the current document in a
bounded RV64 guest. Run > Run x86-64 compiles locally and executes the
result at CPL0 as trusted kernel code. Use trusted examples on this
experimental build. Press F3, type "app c" and press Enter to open the C
window demo. In Notepad choose Run > Run x86-64. Press Space to pause
or resume, Enter to restart and Esc to close. Run > Build .nx64... saves
a new executable. Launch it in Files by selecting Open and confirming Run.
In Console, "app example" launches the interpreted countdown and "app edit"
opens its source in Notepad.

Press F3 and enter "driver check" to compile the three bundled readers,
test each available controller and release the temporary bindings.
Enter "driver example pci" to open the SMBus reader in Notepad.
Choose Run > Build .nx64... and save as /workspace/pci.nx64. Return to
Console and enter "driver load /workspace/pci.nx64". Use "driver list",
then "driver unload 1" with the actual slot number. Installed drivers run
in ring 0 with kernel privilege. Use trusted code only. Local bindings
last until unload or shutdown.

The EDU example takes over the QEMU EDU PCI function's BAR directly in
ring 0. Use QEMU with `-machine q35 -device edu` to try it.

The bundled catalogue works offline with the clock set between January
2026 and December 2028. A live session loses all files on shutdown.

Inside Store press U to download the [signed catalogue](https://terrafirma2026.github.io/nativeos/catalog/native.cat)
from [terrafirma2026/nativeos](https://github.com/terrafirma2026/nativeos/blob/main/docs/catalog/native.cat)
over Ethernet.
This requires a supported NIC, DHCP with DNS, a valid clock and RDSEED.
Choose Install or Update after the catalogue is checked. Hardware packages
are applied only when the local device matches.

## Offline system updates

Use trusted release media. Confirm the ISO checksum through an independent
trusted channel before booting it. The preview requires Secure Boot off on UEFI. The installer never changes Secure Boot
settings or enrolls keys. NativeOS checks a separate Ed25519 signature
on each system update.

For installations using the shared Limine layout, boot a newer signed release
and choose **Install and maintenance**, then press **a**. Pick the installation by number. Confirm the partition GUID
and the old and new generations. Type UPDATE to apply it. Development
images have generation zero. Updates require the detached release signature.
Remove the media and boot the installed system after verification. The updater
preserves the original EFI boot file, workspace, settings and app packages.
Use the Store separately to update installed apps.

If the new desktop will not start, boot trusted recovery media and choose **Install and maintenance**, then press **r**.
Choose the installation and type ROLLBACK. This withdraws the latest update
and selects the preceding valid release or the original installation.
Boot errors after firmware handoff require this manual recovery step.
Keep a backup. A damaged FAT filesystem may need separate repair.
EFI-only installations and the Dell lab layout use different loaders and are ineligible. Never copy marker files by hand.
For release signing and verification see [Preparing a system release](updates.md).

This is an experimental development image. Use a disposable
virtual machine first. It does not include Windows or the Dell dual-boot
menu. Supported hardware is limited to the drivers included in the image.
No physical installation is performed by the build or test scripts.
Keep a separate backup before trying the installer on physical hardware.
The ISO contains no console credentials. Installed SSH is disabled until
a unique 64-byte key is provisioned in `/boot/Console.key` on a fixed x64 installation. The default slot is empty.

The optical filesystem includes TinyCC-source.tar.gz and licenses for
TinyCC and BearSSL. For the complete source and rebuild instructions see
https://github.com/terrafirma2026/nativeos and the matching source ZIP.

## Supervise a Live boot on Linux

Run from `source` with Python 3, qemu-system-x86_64 and matching
OVMF code and variable templates. Override their locations with OVMF_CODE,
OVMF_VARS and QEMU_DATA as for the existing media checks. No Python packages
or network connection are required. Use an ordinary user account.

```sh
python3 media/supervisor.py detect
python3 media/supervisor.py test build/NativeOS.iso --sha256 "$EXPECTED_SHA256" --out run-01
python3 media/supervisor.py status run-01
python3 media/supervisor.py logs run-01
python3 media/test_supervisor.py
```

Set EXPECTED_SHA256 from the trusted build manifest. Choose a fresh output
directory for each test. The supervisor verifies a private ISO copy before
starting QEMU and uses a scratch NVMe disk and temporary firmware variables.
It checks the Live handoff, keyboard and mouse display changes, guest shutdown
and unchanged scratch storage. The host stays up. Exit zero means the smoke
test passed. The deadline defaults to 110 seconds. Use `--timeout 300` on
slower hosts. The supervisor terminates a stalled guest and removes scratch
files. Keep status.json, serial.log, qemu.log and PPM captures private.

Auto selects KVM on x86-64 when /dev/kvm is accessible, otherwise TCG.
Use `--accel tcg` to force emulation. The guest always targets x86-64 UEFI.
A Linux live environment with these dependencies can also run the tool.

### Optional physical radio

The default test has no network adapter. For a dedicated test device only,
append `--wifi 0000:05:00.0` with an address from detect. PCI class 028000
is a candidate, not proof of Wi-Fi or guest driver support. The controller
must already use vfio-pci, have its own IOMMU group and prefer function-level
reset. The tool refuses unsuitable requests and never rebinds a driver.
Do not assign your management adapter. The device remains on vfio-pci.

This mode checks QEMU PCI enumeration, requests a scan through Settings
and saves settings.ppm and scan.ppm. The captures may contain nearby network
names. Review them separately. Success does not certify radio initialization,
association or DHCP. The scan-only mode supplies no passwords or firmware.

### Opt-in Wi-Fi connection cycle

Use a trusted ISO with compatible firmware and an authorized WPA2 Personal
test network. Keep the display font from the matching source tree. Pass
`--wifi-reconnect` alongside `--wifi PCI`. Feed two LF-terminated lines on
standard input using a private pipe from your local profile provider. The
first is the exact printable ASCII SSID (1–32 bytes, no surrounding spaces)
and the second is the printable ASCII passphrase (8–63 bytes). Do not put
passwords in commands, environment variables, traces or the checkout.

```sh
"$PROFILE_PROVIDER" | python3 media/supervisor.py test build/NativeOS.iso \
    --sha256 "$EXPECTED_SHA256" --wifi "$PCI_ADDRESS" --wifi-reconnect \
    --timeout 180 --out run-02
```

Set PROFILE_PROVIDER to the path of your own executable. It must write only
the two lines. Use a trusted host and QEMU with no input tracing. The test
enters the passphrase twice through the guest keyboard. Wi-Fi screen checks
use temporary PPM files removed after each read. The profile is never added
to the ISO. Use a private RAM-backed output directory for sensitive runs.

The supervisor checks the 1280×800 English Settings interface. It waits
for a completed scan, compares the rendered network name and password
prompt before typing, then requires the WPA2 connected indication shown
after DHCP. It requests disconnection, waits for Disconnected and repeats
the join in the same VM. Check for state passed and the ordered wifi array
`["connected","disconnected","reconnected"]` in status.json.

This verifies a supervisor-driven rejoin. It does not establish Internet
access, automatic recovery after RF loss or AP identity. A rendered name
cannot distinguish duplicate SSIDs. Missing firmware, incompatible guest
drivers, a different layout or no matching prompt can prevent the test.

### Passive recovery observation

Use `--wifi-observe 120 --timeout 210` instead of `--wifi-reconnect` with
the same dedicated PCI device and profile pipe. The observation interval
starts after the first DHCP indication. Allow additional time for boot,
the initial join and shutdown. The supervisor never requests a disconnect,
changes the AP or enters credentials again. It watches Settings until the
window ends or recovery is observed, then requests normal guest shutdown.

A pass requires at least 45 seconds of consecutive recognized offline
indications (Disconnected, QuZ reconnecting or QuZ waiting for network)
followed by WPA2 connected. Once the 45 seconds are confirmed, WPA2 association
and DHCP discovery or request screens preserve the result without adding
to the measured loss. Unknown screens and sampling gaps longer than two
seconds break continuity. The supervisor observes guest UI state.
It cannot measure RF strength or establish the cause of a disconnect.

Exit 0 means observed recovery. Exit 2 with state inconclusive means
no qualifying loss or no confirmed recovery within the window. Exit 1
indicates a failed test or deadline. Check the JSON observation field,
loss_seconds (longest continuous span, or the recovered span on success),
connected_samples and window_seconds (configured limit). A stable network
cannot prove recovery. The default and explicit reconnect tests are unchanged.
