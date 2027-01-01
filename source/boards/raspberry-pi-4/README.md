# Raspberry Pi 4 Model B

The Raspberry Pi 4 port uses the [shared ARM64 runtime](../../boot/arm64/README.md). The ISO uses U-Boot for mode selection. On installed drives the firmware loads kernel8.img directly. The same C desktop, window manager, renderer, Files, Notepad, Task Manager and FAT workspace used on PCs run directly at EL1. NativeOS.iso includes PC, Raspberry Pi 4 and [Orange Pi 5 Plus](../orange-pi-5-plus/) payloads.

QEMU boots the desktop with an emulated framebuffer, serial input, a direct DWC2 keyboard or mouse and a writable SD workspace. The AVS thermal sensor uses calibration from the board device tree. Wired Ethernet uses GENET and the shared NativeOS IPv4 stack. Hardware testing is pending.

## Use the universal ISO

| Mode | What starts |
| --- | --- |
| Live | ARM64 NativeOS with a temporary RAM workspace after five seconds. |
| Debug | Temporary ARM64 Linux host with NativeOS in an isolated QEMU Pi 4 guest. |
| Install | The same Linux installer console as on PCs with microSD and USB destinations. |

Use the arrow keys and Enter. **Install erases the entire selected drive.** Back it up first. Press **d**, choose the destination by number and press **f**. Enter the workspace size in MiB or press **a** for all available space. Check the drive name, size and transport before typing **ERASE**. Remove the Live drive before restarting. The installed desktop runs directly on the Pi. USB boot requires a [Pi EEPROM boot order](https://www.raspberrypi.com/documentation/computers/raspberry-pi.html#usb-mass-storage-boot) that includes USB.

The Pi layout requires at least 256 MiB and 512-byte logical sectors. It reserves 1 MiB for alignment and 64 MiB for boot. The FAT32 workspace uses the remaining capacity by default. A custom size of at least 128 MiB leaves the rest unallocated. The PC resize, dual-boot, update and rollback tools do not apply to Pi drives. USB persistence requires a writable xHCI mass-storage device supporting bulk-only transport and READ(10), below 2 TiB. USB installations match a per-installation identifier. Removing the workspace disconnects it until restart.

Pi boot files share the FAT partition used for PC UEFI boot. Board testing requires writing the whole ISO as a raw image to a spare card, which erases its contents. Copying the ISO file onto a filesystem cannot boot the Pi. Physical firmware boot is unconfirmed.

With the ISO mounted at /mnt/native on Linux, run either command from a writable directory containing NativeOS.iso.

    python3 /mnt/native/pi4/pi4.py NativeOS.iso
    bash /mnt/native/pi4/media.sh NativeOS.iso NEW-CARD.img

The first runs the ARM64 desktop in QEMU with a keyboard and serial console. It needs Python 3, mtools, device-tree-compiler and QEMU with raspi4b support. The second creates a persistent microSD image from the same build. It needs Bash, xorriso, mtools, dosfstools and sfdisk. It refuses existing output paths. Neither tool writes physical disks.

## Board bring-up

Core 0 handles GIC interrupts, one-shot timers, networking and the desktop. Cores 1-3 start from device-tree spin tables and sleep in WFI until a targeted interrupt arrives. Installed systems save display scale for the current framebuffer size in the [shared profile store](../../ui/adapters/display_store.h). The desktop uses the firmware framebuffer and reports the image and stack reservation within the first 64 MiB. For large solid regions and unscaled opaque images in the uncached I/O pool the [display driver](../../drivers/gpu/bcm2711.h) can use a full DMA channel granted by both firmware and the device tree. The `gpu` command reports completed batches. The clock shows uptime unless an external real-time clock supplies the time. The SD driver parks the requesting I/O task while the card is busy. The main loop continues handling Ethernet, USB and one-shot timers. Only enabled, compatible SD controllers can supply a workspace.

For initial input, use a PL011 serial terminal at 115200 8N1 with software flow control off. The Pi 4 configuration uses the disable-bt overlay. Ctrl+A through Ctrl+H send F1 through F8. Ctrl+G opens Notepad. Type text, then Ctrl+S and Enter to save.

Device Manager lists PCIe functions behind an active root port. A single idle xHCI endpoint with a free BAR on the Pi 4 direct DMA window can use the shared NativeOS driver. It uses INTx and the shared DMA allocator, I/O tasks and USB stack. The allocator reserves 60–64 MiB for uncached DMA pages. Task stacks and CPU-only allocations use cached memory between the end of the boot stack and 60 MiB. The separate USB-C controller uses DWC2. Its boot role comes from the device tree.

### USB-C device mode

Live and installed media include the Raspberry Pi `dwc2` overlay with `dr_mode=peripheral`. After the controller enters device mode and resets, Device Manager lists **DWC2 device**. The USB-A ports remain independent. If switching fails, the desktop continues without USB-C.

The default image leaves USB-C logically disconnected. Built-in software can register a [USB device profile](../../drivers/usb/DEVICE.md) after discovery. The driver supports composite devices, alternate interface settings and interrupt-driven buffer DMA for bulk, interrupt and isochronous packets in both directions.

For an EP0-only enumeration test on a separately powered board, supply two 32-bit device-tree cells in `/chosen/native,usb-identity`, an assigned USB vendor ID followed by a product ID. This enables one vendor-specific interface with only endpoint zero. It answers standard control requests. It provides no keyboard, mouse or relay. The driver uses buffer DMA for EP0 and a foreground event for interrupt completion. Use a data-capable cable and follow the [Raspberry Pi USB power guidance](https://www.raspberrypi.com/news/usb-gadget-mode-in-raspberry-pi-os-ssh-over-usb/).

To use the USB-C port as a boot keyboard or mouse host instead, change the overlay parameter to `dr_mode=host` on a host-configured board. QEMU uses its host model directly. The register harness tests peripheral setup and reset separately. Physical USB-C enumeration still needs a board test.

The Pi 4 USB-A ports depend on the physical VL805 controller. The bridge can reclaim an already assigned BAR only after the controller has halted. PCIe link training and firmware still need board tests. Keep serial available for the first boot. The shared xHCI audio driver supports compatible 48 kHz USB devices. Open Settings, choose Sound and press Space to preview the selected output. Settings last for the session. Playback has been exercised in QEMU. Input and physical USB audio still need hardware tests.

Wi-Fi, onboard audio, Bluetooth, V3D acceleration, ARM64 app packages and PC partition editing remain unavailable.

## Wired networking and workers

After DHCP, GENET feeds the same TCP and UDP stack as x86-64. A link change retires the old sessions. The stack requires a fresh seed from RNG200 for each lease. If the hardware cannot supply one, the desktop stays available and the stack retries on the next lease.

**SSH is off by default.** The ISO and installer ship without console keys. A private boot environment can supply the 64-byte device-tree property `/chosen/native,console-keys`. The first 32 bytes are a unique Ed25519 host seed. The last 32 are the authorised client's raw Ed25519 public key. Keep the client's private key on the client. Anyone who can read the provisioned tree can copy the host identity. Never distribute that tree.

On a provisioned machine use `ssh -p 2222 lab@ADDRESS` or `sftp -P 2222 lab@ADDRESS`. The workspace is at `/workspace`. Live files are temporary. Use `status`, `net`, `irq` and `cores` for board reports. Run `core 1 benchmark` for one 1,024-sample batch. Use `core 2 start fir` for continuous filter work and `core 2 stop` to return it to sleep. Each command targets the specified worker.

## Board and header drivers

NativeOS reads the BCM2711 GPIO controller and the ACT LED polarity from the device tree. The LED indicates persistent workspace transfers. GENET mixes an available RNG200 word into each new DHCP transaction ID. A fault or empty FIFO leaves the time-based ID in place.

External devices require an enabled controller, a matching pin group and an enabled child in the device tree. NativeOS leaves the standard header buses alone by default.

| Controller | Supported device | Operation |
| --- | --- | --- |
| I²C1, GPIO 2–3 | DS1307 or DS1338 at `0x68` | Read the clock once at startup. The ARM timer advances it. Invalid time or a halted oscillator leaves uptime on screen. |
| SPI0, GPIO 8–11 | `jedec,spi-nor` on active-low CE0, mode 0 | Read the JEDEC ID for Device Manager. No filesystem or flash writes. |

Both transfers use interrupts and a shared 100 ms deadline. A missing peripheral does not block desktop startup. The extended QEMU tests attach an emulated DS1338 and M25P80 and repeat the boot with both devices absent. Physical pins and LED behavior still need a board test.

## Build and test

Run from source on Linux. Use Bash, Clang, LLD, llvm-objcopy, ARM64 libc headers, curl, tar, dosfstools, sfdisk and mtools. The tests also use a host C compiler, libfdt-dev, fdtput, Python 3 with Pillow and QEMU with the raspi4b machine.

    bash boards/raspberry-pi-4/deps.sh
    bash boards/raspberry-pi-4/build.sh
    bash boards/raspberry-pi-4/media.sh
    bash boards/raspberry-pi-4/test.sh

After a full build, test the embedded Live payload with the same VM harness.

    bash boards/raspberry-pi-4/test.sh build/NativeOS.iso

To exercise the U-Boot handoff with PCIe-capable QEMU, run these separately.

    python3 -B boards/raspberry-pi-4/menu_test.py build/NativeOS.iso live
    python3 -B boards/raspberry-pi-4/menu_test.py build/NativeOS.iso install
    python3 -B boards/raspberry-pi-4/menu_test.py build/NativeOS.iso debug
    python3 -B boards/raspberry-pi-4/menu_test.py build/NativeOS.iso install-sd

Set PI_TEST_EXTENDED=1 with QEMU 11.2 and libslirp to exercise isolated DHCP and link changes, the thermal sensor, a PCIe xHCI keyboard and mouse, keyboard hot-plug, 48 kHz USB playback and a read-only USB FAT volume. Both installer tests boot a copy of the destination without the Live medium, save a file and read it back from the workspace. The default tests also run on QEMU 10.2 without GENET.

For the SSH, SFTP, worker and reconnect test, build the standalone card first. With QEMU 11.2, OpenSSH and Python cryptography installed, run the command below from a Linux environment with network namespace privileges. It creates a private loopback network, disposable keys and a copy of the card.

    unshare -n bash -c 'ip link set lo up && python3 -B boards/raspberry-pi-4/network_test.py'

DTC_DIR and PI_FIRMWARE select prepared source and firmware directories. ARM_HEADERS selects the ARM64 include directory. The dependency script fills in missing files in the per-user cache.

The universal ISO assembles the Pi boot files once. Debug boots the same kernel that Install copies to the destination. Install creates the boot and workspace filesystems directly on the selected drive.

The standalone `media.sh` test builder produces build/pi/NativeOS-Pi4.img, a 256 MiB raw card image. It contains a 64 MiB firmware partition and a 128 MiB workspace. Only the second partition of a card with the NativeOS marker, matching geometry and FAT32 label is eligible for workspace writes. An absent or unrecognised card uses temporary RAM. The scripts work on image files only.

The quick test loads the ARM image directly. The menu test loads U-Boot from the ISO and selects a mode. Both bypass the physical Pi EEPROM and VideoCore boot process. The test adjusts a temporary device tree for QEMU's SD wiring and OTG controller. It exercises input and saves a document on a disposable copy of the image. Physical SD routing and HDMI output still require board tests.
