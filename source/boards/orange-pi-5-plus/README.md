# Orange Pi 5 Plus · NativeOS

The shared ISO contains an ARM64 image and installer for the RK3588. This is a development port. Use a board with working U-Boot, initialized DRAM and PSCI firmware. The ISO does not replace SPI flash or supply a Rockchip first-stage loader. Leave the original system drive intact.

Write the ISO as a raw image to spare USB media. This erases the destination. Select the USB device in U-Boot. The FAT partition contains boot.scr and opi5plus/native.img. The script checks the firmware board filename and passes the firmware device tree to NativeOS. A board without U-Boot script discovery can load the same file at 0x02000000 and use booti with its own Orange Pi 5 Plus control tree. Do not use a different model's device tree.

Live uses RAM storage that clears at shutdown. Use the firmware debug UART (normally serial2 at 1500000 8N1). For a visible desktop, enable HDMI in U-Boot. NativeOS can route both HDMI outputs from an idle display controller when the firmware provides the resources listed [below](#hdmi-and-graphics). Without an active display the desktop runs offscreen. No Linux or vendor application runs in Live.

## Install to NVMe, eMMC, microSD or USB

1. Keep U-Boot on SPI or separate media. Fit an M.2 SSD, eMMC module or microSD card before power-on, or connect a separate drive to the USB 3 host. The destination needs 512-byte logical sectors and at least 256 MiB. Back it up. Installation erases the entire destination.
2. Boot the ISO and choose **Install to drive** within five seconds. On U-Boot builds without the boot menu command, interrupt autoboot, enter `setenv native_mode install` and start the ISO from USB. The selection is temporary. A serial console is useful if HDMI is unavailable.
3. Press **d**, choose the destination by number, then press **f**. Select the workspace size in MiB or press **a** to use all available space. Check the disk and type **ERASE** to start.
4. After installation finishes, remove the Live drive and press **r**. Select the installed drive in U-Boot. The board boots NativeOS directly and mounts the matching workspace. If that drive cannot be found, the session uses RAM.

Install runs a temporary Linux host with Rockchip drivers. The installed drive contains a 64 MiB boot partition and the selected FAT32 workspace. It contains no Linux host or installer.

For microSD, use an SDHC or SDXC card larger than 2 GiB in the onboard slot. Boot the installed card through U-Boot so it powers the socket and sets up the bus. The [DesignWare driver](../../drivers/storage/sd/dw_mmc.h) keeps that timing and requires firmware to report both clocks enabled over SCMI. It shares [card transfers](../../drivers/storage/sd/card.h) and workspace checks with eMMC. Leave the card inserted while NativeOS runs. A card change stops I/O until restart.

For eMMC, use a sector-addressed module larger than 2 GiB with a 512-byte logical sector. U-Boot must initialize the pins and power and load boot.scr from the user area. Erasing the user area also erases any bootloader stored there. The installer excludes hardware boot partitions and RPMB. The [RK3588 driver](../../drivers/storage/sd/rk3588.h) checks power, clocks and reset before the [shared SDHCI driver](../../drivers/storage/sd/sdhci.h) selects the card. NativeOS uses ADMA2, one data line and a 24 MHz clock. It declines a different workspace identifier, an active hardware partition or an enabled card write cache.

For NVMe, use firmware that can load boot.scr from namespace 1 on the onboard x4 slot. The installer accepts disks up to 2 TiB. The [RK3588 PCIe driver](../../drivers/pci/rk3588.h) checks the active link, controller configuration, direct DMA and INTA routing. The [shared NVMe driver](../../drivers/storage/nvme/controller.h) uses the same queue setup, timed waits, completion checks and write ordering as the PC builds. An unrecognized workspace opens a RAM session without formatting the disk.

The [RK3588 resource driver](../../drivers/board/rk3588.h) resolves the power and clock controllers once. USB, storage, Ethernet and display drivers check the relevant power domains before accessing hardware. The PCIe driver identifies each root once and shares that list between NVMe and Ethernet. It rejects ambiguous domain numbers and checks power, link state and DMA routing when a driver attaches. The RGA2E accelerator checks the VDPU domain independently of HDMI.

### Workspace activity

The blue LED lights while NativeOS transfers workspace blocks on microSD, eMMC, USB or NVMe. Live RAM operations leave it off. The [indicator driver](../../drivers/board/rk3588_led.h) requires a matching GPIO3_A6 firmware description. It leaves the neighbouring headphone amplifier alone.

## PCIe setup

The M.2 SSD and both Ethernet ports share one [DesignWare bridge driver](../../drivers/pci/designware.h). U-Boot must power the port and train the link. NativeOS checks the bus numbers, the memory range in the device tree and the bridge forwarding window. It can configure an unused bridge on an already trained link. It leaves active mappings in place.

For an inactive device, the [PCI driver](../../drivers/pci/direct.h) sizes the memory BARs, preserves valid assignments and fits missing ones into the available space. It checks the device is idle before enabling bus mastering. This path supports a single function per link, direct DMA, memory below 4 GiB and legacy INTA. It leaves active MSI routes and translated DMA alone. Live can identify an SSD on a configured bridge without enabling it. Only the selected NVMe workspace can claim the drive.

[Register tests](pci_test.h) cover both Ethernet ports and the SSD, including 32-bit and 64-bit BARs, overlapping addresses, failed writes and restoration of the I/O window. The QEMU NVMe test runs the same endpoint code through a virtual PCI host. It cannot test physical link training.

## USB hosts

Use the fixed USB 3 host for Live media. NativeOS can also use the dual-role USB-C port if firmware has already selected host mode and the PHY reports VBUS. Connect the adapter before boot. NativeOS leaves USB-C negotiation and power switching to firmware.

The [RK3588 driver](../../drivers/usb/dwc3/rk3588.h) checks clock gates, reset, power and PHY ownership before probing the controller. Ready hosts use the [shared xHCI engine](../../drivers/usb/dwc3/discover.h) with independent interrupts and DMA queues. The third controller stays disabled in the supplied board description because PCIe uses its lane.

For a keyboard or mouse, you can also use a USB 2 port wired to a ready [OHCI controller](../../drivers/usb/ohci/ohci.h). Connect the device directly or through a [full-speed hub](../../drivers/usb/ohci/hub.h). Firmware must enable the USB domain, clocks and PHY. The [USB 2 driver](../../drivers/usb/host/rk3588_usb2.h) pairs EHCI and OHCI by physical port. A controller without its companion stays visible in Device Manager. NativeOS leaves an active firmware schedule alone. The [shared HID code](../../drivers/usb/classes/hid/bind_hid.h) handles report descriptors, boot protocol and combined receivers.

A ready [EHCI controller](../../drivers/usb/ehci/ehci.h) can mount a directly connected high-speed storage drive using USB bulk-only transport, LUN 0 and 512-byte sectors. Use xHCI for high-speed hubs and audio. USB 2 has been tested in QEMU and register simulations only.

### USB-C device mode

Have firmware leave the USB-C controller idle in peripheral mode. With the [USB2 PHY interrupt](../../drivers/usb/dwc3/rk3588_vbus.h) available, the port can wait for a cable after boot. The control-only identity reconnects when the host returns. Other functions can opt into [automatic reconnection](../../drivers/usb/DEVICE.md#cable-changes). If firmware owns the interrupt, connect the host before boot. NativeOS leaves power negotiation, cable orientation and the data role to firmware.

The [DWC3 driver](../../drivers/usb/dwc3/peripheral.h) exposes the port through the [same device API](../../drivers/usb/DEVICE.md) as the Pi 4. The port waits for a function to supply descriptors and request a connection. For a control-only enumeration test, supply an assigned vendor and product ID using the [shared ARM64 identity setting](../../drivers/usb/DEVICE.md#control-only-enumeration). The fixed host ports remain independent. USB 2 and [SuperSpeed profiles](../../drivers/usb/DEVICE.md#superspeed) can use control, bulk, interrupt and isochronous endpoints. SuperSpeed requires an active USB 3 PHY. A USB 2 host can also enable remote wake. The [register model](../../tests/usb/dwc3_test.c) runs on the build machine and as freestanding ARM64 code in QEMU. Physical streaming and wake timing remain unverified.

## Infrared remote

The [infrared driver](../../drivers/input/rk3588_ir.h) accepts NEC remotes with standard or extended addresses. The receiver stays off until you enable it in the local Console.

1. Run `ir learn`. On one remote, tap **Up**, **Down**, **Left**, **Right**, **OK** and **Back** in that order. Use six distinct buttons.
2. Run `ir` to see the next button or confirm that navigation is ready. The desktop receives arrow keys, Enter and Esc. Only arrows respond to NEC hold codes.
3. Use `ir off` to release the interrupt and forget the buttons. Reboot also clears the mapping.

The receiver shares the [GPIO interrupt driver](../../drivers/board/rk3588_gpio.h) with HDMI input detection. It requires the board’s active-low GPIO4_B3 pin in input mode and an available bank interrupt. [Simulation](ir_test.h) covers timing errors, held keys, competing GPIO owners and teardown. Physical reception remains untested.

## Analog output

The [headphone detector](../../drivers/audio/rk3588_jack.h) shares the GPIO1 interrupt with HDMI input. Each pin settles independently for 50 ms. **Headphones (out)** means the jack is empty. Unplugging stops a headphone preview without switching to the speaker. When jack detection is unavailable the manual controls still work.

Older U-Boot trees invert GPIO1_D3. On this board the driver follows the [corrected active-high wiring](https://lists.infradead.org/pipermail/linux-arm-kernel/2025-August/1055412.html). Both firmware descriptions passed [GPIO simulation](gpio_test.h). Jack detection and LED behaviour still need a physical board test.

In **Settings → Sound**, select **Headphones** or **Speaker** and play the preview. The [Sound router](../../drivers/audio/router.h) mixes the existing preview directly into DMA memory at 48 kHz, stereo, 16 bits. USB audio remains a separate choice. See [HDMI output](#hdmi-audio-output) and [HDMI input](#hdmi-audio-input) for the digital routes.

For a live input level, select **Onboard mic** or **Mic jack** and unmute it. Each input starts muted. Switching inputs or leaving Sound stops capture. The level slider scales the meter. NativeOS does not save a recording. The analog inputs and outputs share one DMA channel, so use USB for one direction if you need both at once.

The [capture driver](../../drivers/audio/rk3588.h) checks the device tree for each microphone pair, the receive pin, clocks, reset and DMA request 1. It uses differential input 2 for the onboard microphone and single-ended input 1 for the jack. The [PL330](../../drivers/dma/pl330.h) fills two alternating 8 KiB buffers. Each completion wakes the foreground to process up to 256 samples per turn. A delayed meter skips stale periods. An overrun or missed completion stops the stream.

The [board driver](../../drivers/audio/rk3588_wiring.h) checks the device tree, power, clocks, pin ownership and interrupt routes. Firmware must leave the audio domain powered, the controllers out of reset, the 1188 MHz GPLL running and PL330 channel 0, event 0 and the transmit request available to NativeOS. The [ES8388](../../drivers/audio/es8388.h) uses the same interrupt-driven I²C driver as the clock. The [driver](../../drivers/audio/rk3588.h) enables only the selected amplifier after setup and disables it on stop. An unconfirmed DMA stop keeps its pages reserved until reset.

[Register tests](audio_test.h) cover setup, both routes, cancellation, underrun and failed transfers. The [PL330 test](../../tests/dma/pl330.sh) needs Clang, LLD and QEMU with the Zynq Cortex-A9 model. It runs the DMA instructions with a RAM word in place of a FIFO. A test-only event paces the simulated receive FIFO. Sample timing, microphone levels, amplifier wiring and audible output still need a physical board test.

## Desktop clock

NativeOS reads the onboard [HYM8563](../../drivers/board/rtc_hym8563.h) once at startup through [I²C6](../../drivers/board/i2c_rk3588.h). The [controller](../../drivers/board/i2c_rk3x.h) uses interrupts and a 25 ms deadline. It leaves alarms and the USB-C controller on the same bus untouched. The [ARM clock](../../drivers/board/arm_rtc.h) advances from that reading using the system timer. It shows uptime if the bus is busy, the clock is stopped, voltage was lost or the reading is invalid.

[Register tests](rtc_test.h) cover both firmware descriptions, pin ownership, interrupt loss, invalid readings and midnight rollover. Electrical timing and battery-backed timekeeping still need physical validation.

## Ethernet

Both onboard 2.5 GbE ports use the [shared PCIe setup](#pcie-setup). The [RTL8125B driver](../../drivers/network/ethernet/rtl8125.h) checks the MAC revision, address and idle state before binding. It preserves a negotiated link. For a disconnected or sleeping PHY, the [startup driver](../../drivers/network/ethernet/rtl8125_phy.h) enables negotiation, checks that the PHY has woken and advertises 10/100, gigabit and 2.5 gigabit modes. Each port has its own one-shot deadlines. Once ready, a port waits for cable interrupts without a periodic link check.

NativeOS uses the controller’s existing PHY microcode. It does not load a Realtek patch or tune the analog front end. Startup has only been exercised in simulation.

One port carries traffic at a time. The second listens for link changes. If the active cable is removed, NativeOS closes the old sessions and requests a fresh address on the remaining link. Each port gets its own [DMA rings](../../drivers/network/ethernet/dma.h) on first use. DHCP, ARP and ping share the Raspberry Pi 4 network path. The ISO ships with SSH off.

TCP and UDP require a complete 256-bit seed. The [ARM entropy driver](../../drivers/board/entropy.h) first asks the firmware. If that service is missing or returns too few words, the [RK3588 driver](../../drivers/board/entropy_rk3588.h) can request a fresh block from the non-secure TRNGv1. It requires an enabled device tree node, an active SCMI clock, an idle seeded generator and a working interrupt route. A request wakes the foreground through the ready interrupt or expires after 10 ms. Losing the link cancels the request and clears partial data. If neither source succeeds, DHCP, ARP and ping remain available.

[Register simulation](../../tests/network/rtl8125_test.c) covers both ports, warm and cold startup, missed register completions, DHCP, ring wrap, malformed frames, failover, a stalled reset and [generator faults](rng_test.h). It cannot establish the quality of hardware randomness. QEMU does not emulate these onboard NICs. Physical link negotiation, interrupt delivery and throughput remain unverified.

## HDMI and graphics

Both HDMI outputs report cable presence through RK3588 hot-plug interrupts. The [pin driver](../../drivers/board/rk3588_pins.h) checks the board’s device tree before routing free hot-plug and monitor data pins. It preserves other pin functions, active GPIO outputs and interrupt users. If setup fails, it restores the fields it changed.

The [power driver](../../drivers/board/rk3588_power.h) can wake the HDMI interface (VO1) and display controller (VOP) on a cable connection. It checks the device tree, clocks and idle signals first. One-shot timers handle memory startup and bus acknowledgements. A missing acknowledgement blocks access to that domain until reboot. Both outputs share each transition. [Simulated tests](power_test.h) cover retained memory, dropped writes, late replies, cancellation and independent input startup.

Once VO1 is ready, [each output](../../drivers/gpu/rk3588_ddc.h) can read up to eight EDID blocks at boot and on reconnect. NativeOS temporarily enables missing transmitter clocks and can initialize the DDC timer from the existing clock tree. Reading a monitor does not start video output. Device Manager shows the monitor name when available. The size marked **EDID** is the first progressive timing the [shared parser](../../drivers/gpu/edid.h) recognizes. An active desktop keeps its current mode. A busy bus, an invalid response or a timeout leaves cable sensing available. [Tests](ddc_test.h) use simulated transmitters.

Input sensing needs an enabled receiver with its active-low GPIO1_C6 pin configured as an input and the GPIO interrupt bank free. The U-Boot 2025.10 tree leaves the receiver disabled. NativeOS leaves that hardware alone. Settings shows connector state after a one-shot debounce. A 5 V indication only reports source power.

In **Settings → Display**, drag independent screens together at an edge or select **Make primary**. Installed systems save the arrangement, primary screen and scale in the [shared settings store](../../ui/adapters/settings.h). Restore requires matching connectors and dimensions. HDMI also requires a matching [monitor identity](../../drivers/gpu/edid.h). A delayed identification cannot undo a manual change. Live sessions keep changes in RAM. The [ARM display adapter](../../drivers/gpu/arm_layout.h) uses the PC [layout engine](../../drivers/gpu/layout.h), including pointer movement across seams. HDMI ports sharing one video route appear as mirrors. A connected port without a verified desktop surface stays inactive. An unmatched firmware surface is listed separately as a boot framebuffer.

The [framebuffer driver](../../drivers/gpu/simplefb.h) accepts up to two independent 32-bit firmware surfaces with matching channel order and disjoint memory. Where possible, the [VOP2 driver](../../drivers/gpu/rk3588_vop.h) matches the address, stride, size and format to an HDMI route. Without a firmware framebuffer, it can take over two running progressive RGB eSmart planes. Each may be up to 4096 × 2160, with a combined limit of 34 MiB for scanout. Reconnecting a cable can restore a running route.

The [scanout driver](../../drivers/gpu/rk3588_scanout.h) can reuse a standby route. When all four video ports are in standby, the [routing driver](../../drivers/gpu/rk3588_route.h) can instead assign independent eSmart layers to HDMI 0 and HDMI 1. It checks the device tree connections in both directions, enables local clocks and selects each transmitter’s pixel clock. Two blank frame interrupts confirm the shared port and layer assignments before pixel DMA starts. A later connection uses its reserved layer without moving the first display.

Firmware must supply working parent clocks, released resets and direct DMA addressing. A powered-down domain needs its clock list in the device tree and an idle bus. NativeOS leaves partial power transitions to firmware. NativeOS leaves a busy mixer alone. It uses progressive RGB8 timings with positive sync advertised by the monitor.

- With a running link, the driver matches the existing pixel clock up to 340 MHz. Active AVI packets require the original timing.
- With the HDMI PHY off, the [HDPTX driver](../../drivers/gpu/rk3588_link.h) can start a 74.25, 148.5 or 297 MHz link. It uses video-only TMDS, leaves DisplayPort and busy transmitters alone and waits for lock using one-shot deadlines.

Both paths clear the buffer in 64 KiB steps. The screen joins the desktop once an interrupt confirms the frame uses the requested buffer. If the interrupt is lost, the driver retains the buffer and clocks because the hardware may still be reading. [Register simulations](vop_test.h) cover disconnects during startup, clock failure on one port, recovery, a missed frame interrupt and independent 1080p and 720p outputs.

The [RGA2E driver](../../drivers/gpu/rk3588_rga.h) can accelerate solid fills and unscaled, opaque copies from the DMA pool across two independent screens. It splits a window at the screen edge and uses each framebuffer’s own address and row stride. Several changed regions can share one submission. A screen outside the accelerator’s address range stays on the CPU. It needs the VDPU power domain and shared clock roots active, resets released, a direct 32-bit scanout and the supported 3.2.63318 revision. With RGA2E alone the [shared renderer](../../drivers/gpu/tiles.h) leaves text, blends, scaling and cached images to the CPU. The [command encoder](../../drivers/gpu/rga2.h) reserves 12 KiB on attachment. It submits a batch only for eligible damage and wakes the waiting job on completion or timeout.

The [register simulation](../../tests/gpu/rga2_test.c) compares both framebuffers against CPU output, including row padding, horizontal and vertical seams, a disconnected display and failure after the first command. Physical rendering speed, colour order and reset timing are unverified. Cable events do not switch display modes or start capture.

## Mali-G610

The [RK3588 driver](../../drivers/gpu/rk3588_mali.h) lists the GPU even when it cannot bind. It checks the device tree, power, clocks and resets before reading the hardware ID. Firmware must leave the GPU domain powered and clocked. The desktop can use RGA2E independently.

Run `gpu` in Console or over SSH for the core count, address widths, raw cycle counter and last GPU check. To test an idle GPU, run `gpu check` locally, then `gpu` again for the result.

The [control driver](../../drivers/gpu/mali_csf.h) powers up L2, asks the [GPU MMU](../../drivers/gpu/mali_mmu.h) to install and remove a single data mapping in address space 0, flushes the caches and powers down L2. The first check reserves up to 20 KiB from the shared DMA pool for the page tables and one scratch page. Later checks reuse the same allocation. GPU and MMU interrupts advance the sequence. Each operation has a 20 ms timeout. A fault or lost completion disables further checks until restart.

[Simulation](mali_test.h) walks the tables independently for 32 through 48 virtual address bits and exercises interrupt order, changed ownership, faults and timeouts. The command-stream controller stays disabled. A successful check confirms the mapping commands completed. It does not exercise GPU memory traffic or shader execution.

### Command processor

The ISO ships without Arm device firmware. No file is needed for the desktop, RGA2E, `gpu` or `gpu check`.

For driver development, the local Console accepts `gpu csf`. This runs device code on the GPU. Use only trusted Arm CSF firmware for **architecture 10.8** at `/workspace/firmware/mali_csffw.bin`. There is no automatic loading at boot, on file transfer or over SSH. Check that `gpu` reports a powered and idle Mali first.

The [loader](../../drivers/gpu/mali_firmware.h) prepares private DMA pages and maps the sections into GPU address space 0. NativeOS starts the command processor, sends one global ping, requests halt and disables the processor before unmapping. After a confirmed cache flush and power-down it releases the temporary pages. Run `gpu` again to read the result and last successful interface version. An unconfirmed stop keeps the pages reserved until restart.

For a stronger check, run `gpu queue` locally with the same file. It needs a second GPU address space and a compute stream. The driver submits a 64-byte stream that increments a counter in DMA memory. Success requires the expected counter, a drained stream, termination and shutdown. A missing completion or device fault stops the check and reserves the DMA pages until restart.

Run `gpu blit` locally to exercise a [Valhall compute shader](../../drivers/gpu/valhall.h) with the same firmware. It copies 32 × 16 pixels between private GPU buffers with different row lengths. Check `gpu` for `CSF blit passed` after shutdown. NativeOS checks the destination and its padding. The desktop continues using RGA2E or the CPU.

The [queue model](queue_test.h) reads the stream through the programmed page tables. A [small instruction model](valhall_test.h) executes the copy and tests incorrect pixels and padding. [Firmware tests](csf_test.h) use synthetic sections and simulated replies. Physical shader execution and Arm firmware compatibility remain unverified.

### Desktop fills and text

With the same firmware, run `gpu on` in the local Console. NativeOS first runs the offscreen copy. When `gpu` reports `Mali desktop ready`, [Mali](../../drivers/gpu/mali_frame.h) can draw layered rectangles and 11–14 px hinted text. The shared tile planner clips borders, highlights and glyphs at both display edges. A translucent highlight over a single colour becomes a solid fill with the same colour calculation as the CPU. The driver maps the font once per session. If either screen cannot draw its part of a tile, the CPU renders the complete tile. Overlapping letters, scaled text and nonuniform letter backgrounds stay on the CPU. RGA2E can handle eligible image copies and remaining fills in the same frame. These paths have **simulation coverage only**.

The session keeps the queue open and maps eligible scanouts once. A plane needs a page-aligned address below 4 GiB and a span of at most 64 MiB. Firmware buffers must occupy whole pages in known RAM. Existing screens can change position. To include a new framebuffer, run `gpu off`, wait for `gpu` to report `Mali stopped` and run `gpu on` again. A lost frame completion blocks further rendering to avoid overwriting an active GPU target. Restart to recover.

[Frame tests](frame_test.h) exercise all 256 coverage values across page boundaries, use two different row strides and wrap the command ring repeatedly. [Compositor tests](../../tests/gpu/rga2_test.c) compare simulated fills, image copies and CPU regions with software-only rendering.

## HDMI input

The [receiver](../../drivers/gpu/rk3588_rx.h) and [capture driver](../../drivers/gpu/rk3588_capture.h) are tested with simulated registers only. The ISO installer tree describes the input, but Live and installed NativeOS use the firmware tree. U-Boot 2025.10 disables the receiver there. These commands require firmware with an enabled receiver, released resets, working clocks and directly routed interrupts. The local `hdmi on` command can wake VO1 independently of VOP. Use `hdmi off` to cancel a pending request. Only a local capture request can claim the receiver’s data and hot-plug pins. NativeOS leaves busy pins and the CEC line alone.

Use the local Console with an unprotected progressive RGB8 source. Input is off until requested.

| Command | Action |
| --- | --- |
| `hdmi on` | Present 1080p60 and 720p60 modes and start receiver setup. |
| `hdmi` | Check acquisition status, measured dimensions and refresh rate. |
| `hdmi stream` | Start continuous 1080p or 720p capture. Use `hdmi` to read the frame count. |
| `hdmi grab` | Hold the next frame. Without a running stream this takes a single snapshot. Wait for “frame ready”. |
| `hdmi save` | Save the held frame to /workspace/HDMI.bmp and release it. Move a previous image first. |
| `hdmi discard` | Release a held frame without saving. |
| `hdmi stop` | Stop DMA at the next idle interrupt. Keep the input connected and any held frame available. |
| `hdmi off` | Stop DMA, disconnect the sink and discard any unsaved frame. |

A [frame consumer](../../drivers/gpu/capture.h) receives a top-down BGR24 view in the foreground. The driver selects the next buffer at mid-frame and publishes the finished buffer at idle. While a callback or snapshot holds that buffer, the receiver keeps writing to the other one and skips delivery. The console streams into RAM without opening a file.

The shared 64 MiB DMA pool must have about 25.3 MiB of contiguous space per buffer in case the source changes resolution. A single grab uses one buffer. Streaming uses two. A large display can leave too little space for both. After an unconfirmed transfer the driver keeps that memory unavailable until reboot. A missing PHY interrupt ends startup on a one-shot timeout. Recording to a video file is unavailable.

### HDMI audio output

In **Settings → Sound**, choose **HDMI OUT 0** or **HDMI OUT 1** and play the preview. Each port needs an active RGB8 TMDS picture and a display that advertises 48 kHz, 16-bit stereo PCM in its EDID. NativeOS checks the connected display again when you start playback.

The [transmitter driver](../../drivers/audio/rk3588_hdmi_tx.h) uses I²S5 or I²S6 and the same PCM buffer and interrupt-driven playback as the analog outputs. The [HDMI routes](../../drivers/audio/rk3588_hdmi.h) share one DMA controller, so only one onboard stream runs at a time. Both ports passed [register simulation](hdmi_audio_test.h). Physical sound and link stability still need a board test.

### HDMI audio input

The [HDMI audio driver](../../drivers/audio/rk3588_hdmi.h) needs an enabled HDMI receiver and I²S7 in the firmware device tree, with DMA controller 2 request 21 available. Both device trees used for the tests disable I²S7 by default. NativeOS leaves that route hidden unless the wiring is enabled. The receiver then advertises stereo 16-bit PCM at 48 kHz.

1. Connect a source using that audio format. Run `hdmi on` and wait for a locked picture.
2. Run `hdmi stream`. Once `hdmi` shows frames arriving, open **Settings → Sound**.
3. Select **HDMI input** and unmute to see the level. Leaving Sound stops audio. The saved input choice always reopens muted. Use `hdmi stop` to stop the video stream too.

Input uses the same [PL330 ring and level meter](../../drivers/audio/rk3588.h) as the microphones. DMA completions drive the receiver clock adjustment. A lost video stream, unsupported sample rate, FIFO error or missing completion ends capture. The meter does not record a file or play audio through the speakers. [Register tests](hdmi_audio_test.h) simulate enabled wiring. Actual audio levels and clock tracking still need a board test.

## Analog buttons and sensors

Run `sensors` in Console or over SSH to see the thermal channels, requested fan duty and the state and press count of Mask ROM and Recovery. Reading the report leaves fan control and interrupt settings alone. Holding either button at startup sets its initial state without counting a press. NativeOS assigns neither button a reset or boot action.

The [input driver](../../drivers/input/adc_keys.h) accepts one button per declared analog channel. The [RK3588 SARADC driver](../../drivers/board/rk3588_saradc.h) programs hardware scanning, debounce and threshold interrupts. Holding a button needs no CPU polling. [Simulated tests](adc_test.h) cover both device trees, simultaneous presses, held keys and failed setup. Physical voltages and debounce timing still need board validation.

## Temperature and cooling

Settings and Task Manager show the hottest valid package or CPU cluster reading. The [TSADC driver](../../drivers/board/rk3588_thermal.h) uses all seven channels for cooling, including the GPU and NPU. It reads firmware-owned automatic sensors without changing their shutdown policy. On a cold start it requires a supported device-tree shutdown route before starting conversions.

The [fan driver](../../drivers/board/rk3588_pwm.h) uses the same pin driver as HDMI and checks power and clocks before claiming an idle PWM3 channel. It uses the board's two cooling trips, requests full duty at 85 °C or on invalid data, and leaves an active firmware PWM alone. Rising temperatures can trigger an interrupt. The normal desktop sample handles cooldown. Simulated tests cover register programming and thresholds. Fan speed, sensor accuracy and physical thermal shutdown still need a board test.

## Validation

From source, after preparing the Raspberry Pi toolchain and U-Boot sources, run

    bash boards/orange-pi-5-plus/build.sh
    bash boards/orange-pi-5-plus/test.sh

The first command builds the board payload. The second compiles the Orange Pi device tree from the U-Boot sources and tests discovery, then builds a separate QEMU virt test image in a temporary directory. The test uses eight virtual CPUs, GICv3, PSCI, PL011, two xHCI controllers and two RAM framebuffers. It checks pointer movement across a 1024 × 768 and an 800 × 600 surface with padded rows. It moves a keyboard between hosts and checks both interrupt lines. OHCI tests cover direct input, removing a nested hub during key repeat, continued mouse input on a sibling port and reconnecting the keyboard. A larger tree uses four hubs, fifteen mice and a keyboard to exercise the extended DMA schedule. [EHCI tests](ehci_test.py) exercise repeated removal, interrupted connection setup and remounting. The ISO installation test saves a file through EHCI and reopens the workspace on both xHCI hosts. [Register tests](usb_test.h) exercise the board-specific USB handoff separately. The host tests simulate connector registers, GPIO ownership, named interrupts and framebuffer handoff. The VOP2 tests exercise the DMA allocator and display span writer with simulated scanout registers. QEMU does not emulate the RK3588 SoC. No physical boot has been tested.

Pass the built ISO path to test.sh to exercise disposable NVMe, eMMC, microSD and USB installations, drive exclusion, the installed U-Boot script and file persistence in QEMU. QEMU models both card slots with SDHCI. The [DesignWare simulation](../../tests/storage/dw_mmc_test.c) exercises DMA descriptors, interrupt ordering, removal and failed transfers separately. The test builds a temporary virt U-Boot and replaces the installed payload on a disposable SSD with the virt build. It boots the SSD twice and checks for a real NVMe interrupt. The RK3588 PCIe link, address windows and SMMU state are tested separately with simulated registers.

Debug is unavailable on this board. An inventory entry without a bound driver does not enable the hardware. HDMI FRL remains unavailable. Physical Mali acceleration has not been tested. The power sequences have only been exercised in register simulation. HDMI electrical behavior, incoming pixel order and real DMA completion still require board validation.
