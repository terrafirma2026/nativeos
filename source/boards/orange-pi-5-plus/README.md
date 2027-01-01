# Orange Pi 5 Plus · NativeOS Live

The shared ISO contains an ARM64 Live image for the RK3588. This is a development port. Use a board with working U-Boot, initialized DRAM and PSCI firmware. The ISO does not replace SPI flash or supply a Rockchip first-stage loader. Leave the original system drive intact.

Write the ISO as a raw image to spare USB media. This erases the destination. Select the USB device in U-Boot. The FAT partition contains boot.scr and opi5plus/native.img. The script checks the firmware board filename and passes the firmware device tree to NativeOS. A board without U-Boot script discovery can load the same file at 0x02000000 and use booti with its own Orange Pi 5 Plus control tree. Do not use a different model's device tree.

The desktop uses RAM storage that clears at shutdown. Use the firmware debug UART (normally serial2 at 1500000 8N1). A visible desktop requires an active 32-bit simple framebuffer. Without one the desktop renders offscreen. USB requires an enabled DWC3 in host mode with firmware-initialized power, clocks and PHY. No Linux or vendor application runs in Live.

## Validation

From source, after preparing the Raspberry Pi toolchain and U-Boot sources, run

    bash boards/orange-pi-5-plus/build.sh
    bash boards/orange-pi-5-plus/test.sh

The first command builds the board payload. The second compiles the Orange Pi device tree from the U-Boot sources and tests discovery, then builds a separate QEMU virt test image in a temporary directory. The test uses eight virtual CPUs, GICv3, PSCI, PL011, an emulated xHCI BAR and a RAM framebuffer. QEMU does not emulate the RK3588 SoC. No physical boot has been tested.

Install and Debug are unavailable on this board. An inventory entry without a bound driver does not enable the hardware. Native HDMI capture, display modesetting and Mali acceleration are not yet available.
