# NativeOS setup guide

[Overview](README.md) · [Source map](source/README.md) · [Event engine](source/core/ENGINE.md)

## Build and test

Use x86-64 Linux or WSL. Run the commands below from the repository root. The console builds from bundled C sources. Set `EFI_PREFIX` if GNU-EFI is installed outside `/usr`.

### Build NativeOS.iso

One image covers BIOS, IA32 UEFI, x64 UEFI and two ARM64 board ports. Prepare an x86-64 Linux environment with IA32 execution support. The installer build uses chroot. Use a disposable Linux environment. The setup needs root and the installer build uses sudo for chroot when running as a regular user. Keep the two Alpine roots on the Linux filesystem, outside the checkout.

Install GNU-EFI, GCC with multilib and 32-bit development headers, make, binutils, file, Python 3.10+, Python cryptography and CA certificates. TinyCC needs Clang with a RISC-V target, LLD and llvm-objcopy. On Ubuntu also install `bison flex swig libssl-dev python3-dev python3-setuptools libc6-dev-arm64-cross libfdt-dev device-tree-compiler curl xorriso dosfstools mtools gdisk fdisk rsync cpio zstd kmod ntfs-3g e2fsprogs`.

Run this setup once from the repository root. If reusing an older build environment, prepare a fresh x86 root with the Debug packages. The two Linux roots must start empty. The i686, x86-64 and ARM64 desktops use C and assembly.

```sh
cd source
export LIMINE_DIR="$HOME/.cache/nativeos/limine"
mkdir -p "$LIMINE_DIR"
curl -fLSs https://github.com/Limine-Bootloader/Limine/releases/download/v12.12.0/limine-binary.tar.xz \
  | tar xJ --strip-components=1 -C "$LIMINE_DIR"
make -C "$LIMINE_DIR"
bash boards/raspberry-pi-4/deps.sh
sudo bash media/debug/deps.sh "$HOME/.cache/nativeos/alpine"
sudo bash media/debug/deps.sh "$HOME/.cache/nativeos/alpine-x86" x86
bash boards/raspberry-pi-4/prepare.sh
```

For subsequent builds, run one command from `source` with `LIMINE_DIR` set.

```sh
bash build.sh
```

For Orange Pi 5 Plus, see [Live and NVMe or USB installation](source/boards/orange-pi-5-plus/README.md). The ISO uses existing U-Boot. If your build cache predates this installer, rerun the ARM preparation command above to add the Rockchip kernel.

For Pi 4, see the [Pi 4 instructions](source/boards/raspberry-pi-4/README.md#use-the-universal-iso). The ISO includes the Pi boot menu, ARM64 Linux host and optional offline card builder.

On a PC, boot **`build/NativeOS.iso`** from USB or optical media. The bootloader selects the CPU architecture. The ELF outputs are build components. The optional wallpaper comes from `build/Alpine.bgrx` or `NATIVE_WALLPAPER`. A clean checkout uses a solid background.

Use the arrow keys and Enter. **NativeOS Live** starts after five seconds and keeps files in RAM. UEFI requires Secure Boot off. See [boot modes and hardware requirements](source/boot/x86/multiboot/README.md) and the [illustrated installation guide](https://terrafirma2026.github.io/nativeos/install.html).

GitHub Pages publishes `docs/` from `main` in [terrafirma2026/nativeos](https://github.com/terrafirma2026/nativeos).

See [Store signing](source/packages/README.md) before making a release. Version 21.1 pins the owner’s public key. Keep the signing file outside the repository and retain a protected backup of the signing account. Verify live downloads with the optional [network test](source/network/https/README.md). The manual [release workflow](.github/workflows/native-preview.yml) on the 2026 repository builds and tests `main`. It stages an ISO, catalogue and checksums for review in a draft release.

### Linux-hosted Debug

Choose **Debug** from the boot menu. Limine selects the Linux host and desktop for the CPU. The [Debug guide](source/media/README.md#debug) describes
the virtual devices, Wi-Fi setup and RAM workspace. Use `NATIVE_DEBUG_ROOT` and `NATIVE_DEBUG32_ROOT` to override the default build roots. Reuse both directories for subsequent builds. To refresh either one, prepare a new empty directory. The default build produces both ELF desktops. Only the Dell lab profile builds a standalone Native EFI application.

### Install to a drive

Boot the same ISO on BIOS or UEFI. On GPT, BIOS needs two free entries, unused boot code and an empty alignment gap before the first MiB. Existing MBR disks need 512-byte sectors, a free primary slot and unused sectors 1–62. [Check the layout](source/boot/x86/multiboot/README.md#installed-layout) before installing.

On all three paths, select **Install and maintenance**, then press **d**. Check the drive path, serial when available, capacity and partition map. **R** refreshes the list. Select an unallocated gap, a blank drive or an eligible FAT32, NTFS or ext4 partition. The confirmation screen shows the exact sectors. Read the [installation guide](source/media/README.md) before saving. NativeOS uses a separate EFI partition and can coexist with NTFS and Linux partitions on the same physical disk. The existing firmware order is preserved when you opt to append the NativeOS entry.

For plain NTFS or ext4, [shrink and install](source/media/partition/README.md) in the same ISO session. Back up important files and keep recovery keys available. For encrypted disks, use the owning operating system's disk tools. On GPT, the installer checks both copies of the 128-entry table and detects 512, 1024, 2048 or 4096-byte logical sectors. NVMe and direct SATA AHCI support a persistent workspace. USB installations use a temporary workspace. Choose **p** in Install for partition changes or, on UEFI, **e** to register an existing installation with UEFI.

### Secure Boot

**The preview ISO is unsigned. It needs Secure Boot off for both the live session and the installed desktop.** BIOS uses the same image. The installer leaves firmware security settings and keys alone.

To keep Secure Boot enabled on your PC, [try the preview in a virtual machine](#try-the-desktop-in-qemu) with Secure Boot off. If the firmware rejects the boot application, the NativeOS menu cannot appear.

The Store still verifies its catalogue. **Update NativeOS** needs a [release signed by the NativeOS maintainer](source/media/updates.md). The preview ISO can run live and install a fresh system. It cannot supply an update.

### Try the desktop in QEMU

After building the ISO, run this from the repository root on Linux with QEMU and OVMF. Adjust `ovmf` if your distribution uses another firmware directory.

```sh
iso=source/build/NativeOS.iso
ovmf=/usr/share/OVMF
qemu-system-x86_64 -machine q35 -accel tcg -cpu max -smp 4 -m 512 -nic none \
  -drive if=pflash,format=raw,readonly=on,file="$ovmf/OVMF_CODE_4M.fd" \
  -drive if=pflash,format=raw,snapshot=on,file="$ovmf/OVMF_VARS_4M.fd" \
  -device qemu-xhci,id=x -device usb-kbd,bus=x.0 -device usb-mouse,bus=x.0 \
  -drive media=cdrom,format=raw,readonly=on,file="$iso"
```

Press Enter for **NativeOS Live**. The VM has a read-only CD and no writable drive. Its firmware settings are temporary. Choose **Start → Shut down** to exit. Changes to the live workspace disappear at shutdown.

### Automated VM tests

Install QEMU x86, OVMF for both firmware widths, Python Pillow, gdisk, mtools, ntfs-3g and dosfstools. These tests use disposable disks. See [firmware paths](source/boot/x86/multiboot/README.md#reproduce) for `OVMF32` and `OVMF`.

```sh
cd source
bash check.sh
bash packages/check.sh
python3 media/check-universal.py build/NativeOS.iso
python3 media/check.py build/NativeOS.iso --screens build/proof
python3 media/check-debug.py build/NativeOS.iso --shutdown --screens build/proof
python3 media/check-debug.py build/NativeOS.iso --firmware bios --i686 --minimal --screens build/proof32
python3 media/check-install.py build/NativeOS.iso --screens build/installer
bash media/check-boot.sh
python3 -B -m unittest discover -s media/partition -p test_slots.py
```

The first VM suite covers both CPU widths, input, storage, Ethernet and installed persistence. The remaining tests exercise power controls, Debug, disk management and Windows menu selection with a test EFI application.

## Desktop shortcuts

Press the **Windows key** for Start. **F2** opens Files, **F3** opens Console, **F7** opens Notepad and **F8** shows mounted drives. Type `help` in Console for the command list.

**Ctrl+Shift+Esc** opens [Task Manager](source/README.md#task-manager) on Processes. **F4** reopens the last view. Use the arrow keys to select an app, **Enter** to bring it forward and **Delete** to request a normal close.

- In **Store**, install Counter, choose **Edit** and press **F5** in Notepad. The example sums 1 through 10 and returns 55. Changing 10 to 20 gives 210. The [Store guide](source/packages/README.md) covers catalogue updates and offline TinyCC installation.
- To build a **C window**, enter `app c` in Console and choose **Run → Run x86-64** in Notepad. Space pauses the [timer](source/dev/README.md#a-window-in-c) and Enter restarts it. Choose **Run → Build .nx64...** to save it for later.
- To test the bundled **PCI drivers**, enter `driver check` in Console. See [loading and installing drivers](source/drivers/modules/README.md) for temporary and persistent bindings.

Local x86-64 applications and drivers run in ring 0 with full hardware access. Only run code you trust.

## Pointer speed

Open **Settings → Mouse** and drag the slider, click a label, or use the left and right arrow keys. The four settings multiply horizontal and vertical movement by 1, 2, 3 or 4. The default is 1×. The wheel and USB report rate stay unchanged. Installed systems save the choice with the other desktop settings.

## Wireless adapters

The standard Live/Install build supports the Intel 8265 path and a [QuZ/JF1 transport](source/drivers/network/wifi/quz/README.md). The standard C build includes both drivers. Set `NATIVE_QUZ_FIRMWARE` to the verified API 77 file to include it on the ISO and installed drive. Open Settings → Wi-Fi to scan, select a WPA2 Personal network and enter its password for this session.

## Dell debug profile

The original Dell installation is a separate hardware test target. From the repository root, `bash source/build.sh --dell-debug` writes `source/build/dell-debug/native.efi`. The ISO never needs this file. The older instrumented VM uses a synthetic Dell layout and builds its own copy in a temporary directory. To run it, add exfatprogs and ntfs-3g.

```sh
bash source/boot/x86/efi/menu/build.sh
NATIVE_VM_CPU=max bash source/check-storage.sh
```

The [VM harness](source/check-storage.sh) uses disposable disks and an instrumented copy of NativeOS. Set `OVMF_CODE`, `OVMF_VARS` and `QEMU_DATA` if your distribution stores these files outside the default paths.

The [SSH](source/services/console/check.sh) and [SFTP](source/services/console/check-dual.sh) tests use temporary keys in an isolated network namespace. They require TUN, iproute2, OpenSSH and Python 3.

### Reference machine

The following details describe the existing OptiPlex setup. The [NVMe profile](source/platform/optiplex.h) and [partition checks](source/filesystem/labdisk.h) bind disk access to that layout. The Windows launchers in [tools/dell](tools/dell) assume the original network address and key paths.

### Boot and recovery

The [boot menu](source/boot/x86/efi/menu) uses the [shared chooser](source/display/chooser.h) and loads `Native.efi` from `\EFI\OptiPlexLab`. Space pauses the countdown. Use the arrow keys and Enter to select **NativeOS** or **Windows**, or Esc to return to firmware.

On the reference PC, F12 lets you select the Windows drive directly. The [recovery application](source/boot/x86/efi/recovery) can start Windows from removable media. Build it with `bash source/boot/x86/efi/recovery/build.sh`. The [Windows-first script](tools/dell/Windows-First.cmd) changes the original machine’s boot order and is specific to that setup.

### SSH and SFTP

The [console](source/services/console) uses the account `lab` on TCP port `2222`. Each machine needs a private `\EFI\OptiPlexLab\Console.key` file containing the 32-byte Ed25519 host seed followed by the workstation’s 32-byte public key. Keep this file private and out of source control. SSH stays off without provisioning.

On the reference workstation, the launchers use `lab_ed25519` and `known_hosts` under `%LOCALAPPDATA%\OptiPlexLab`. Verify the displayed IP address and pinned host key before connecting. Keep the service on a trusted LAN.

On the Dell development build, run `desktop bench` over SSH while the desktop is idle. Core 0 rotates between the inline readiness check, the same check inside a function call and an empty call. Each row reports elapsed TSC ticks for batches of 2,048 iterations and the median time per iteration across 101 batches. Interrupts remain enabled and the engine runs between rounds. These figures measure idle throughput. They exclude input handling, drawing and display latency.

Run `cycles` for a breakdown of the idle decision. The header identifies the counter. The supported Dell uses APERF active cycles. A VM reports TSC ticks. Each row gives raw minimum, median and maximum totals from 51 batches. To estimate the cost per step, subtract the median counter pair from the row median and divide by 512. Leave the loop row as a reference. The work and loop can overlap.

The command samples live state between yields. It includes the SSH job in the device and idle checks. The device checks overlap with the full idle decision, so adding the rows would count some work twice. The TSC read is timed separately. These measurements exclude the actual wait, interrupt delivery and rendering. Use `irq latency` and `jitter` to measure wakeups.

Use `help` to see available commands. Try `status`, `board`, `net` and `irq` to inspect the running machine. The `boot verify` command reads the current firmware boot entries.

SFTP exposes the workspace at `/workspace`, the EFI system partition at `/efi` and supported removable volumes at `/usb`, `/usb2` and so on. **Writes under `/efi` can affect Windows, NativeOS and the private host key.** Keep a recovery copy and verify any replacement before restarting. An interrupted overwrite can leave the machine unbootable. There is no automatic rollback.
