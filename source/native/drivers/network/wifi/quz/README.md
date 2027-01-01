# Intel QuZ/JF1 on NativeOS

Use the standard Live/Install ISO. Selection is by PCI function and radio, independent of PC brand. Native binds the first successfully probed adapter in PCI inventory order. It runs one station at a time. Intel 8265 keeps its API 36 driver. QuZ requires Intel 8086:a0f0 revision 20, subsystem 8086:42a4, CSR revision 0x351 and RF 0x108110. Other A0F0 variants are not interchangeable. Native rejects unverified MMIO and an already active bus master. QuZ uses the [shared DMA engine](../../../../core/ENGINE.md) with its PCI requester ID. With translation active the engine must install or verify the entire mapping before the radio can start.

## Firmware and build

Provide your own `iwlwifi-QuZ-a0-jf-b0-77.ucode` from linux-firmware. This driver checks the exact API 77 revision, 1,322,980 bytes, SHA-256 `9bcef13f878c4d3310281fb155c409a8c0ae236a689fa7c7810bce225c88650d`. A different file with the same name is rejected. No firmware is bundled in the repository. The [matching upstream image](https://kernel.googlesource.com/pub/scm/linux/kernel/git/firmware/linux-firmware.git/+/69e83a8d32f887e8c492b27ed273629ced841aab/iwlwifi-QuZ-a0-jf-b0-77.ucode) has version 77.b405f9d4.

From the repository root, build a Live ISO with the firmware as a boot module.

```sh
NATIVE_QUZ_FIRMWARE=/path/to/iwlwifi-QuZ-a0-jf-b0-77.ucode bash source/native/build.sh
```

Limine passes the optional `/boot/quz.ucode` module to both desktops.
If it is omitted, put the file with its original name in `/workspace/firmware/` on an installed system.

The C driver owns PCI, DMA, task scheduling and the station. The standard GCC build includes the freestanding C transport. No paired loader, Windows client or saved profile is required.

## Connect and verify

In Settings → Wi-Fi, choose Scan or press R. Select a WPA2 Personal network with the mouse or arrows and Enter. Type the password (8–63 printable ASCII characters) and press Enter. Esc cancels entry. Stop disconnects or cancels a scan. Re-enter the password after reboot. Open networks, WPA3-only access points and persistent credentials are outside this flow.

Check for a DHCP address, then verify ARP and ping from a peer on the same network. Repeat after disconnect, lease expiry and reboot with Ethernet both up and down. Test the 8265 separately. Wireless SSH/SFTP is outside this change.

## Scheduling and shutdown

QuZ requests two MSI-X slots on the same BSP Wi-Fi vector. Slot 0 handles RX queue zero and slot 1 handles device events. Every reset rebuilds the Intel IVAR mapping. Foreground service acknowledges both cause banks before clearing the vector auto-mask. Conventional MSI uses one message and the CSR cause register. See Intel's [register definitions](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/iwl-csr.h#L585-L636) and [IVAR programming](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/pcie/trans.c#L1095-L1222).

Pin-only devices require a direct PCI assignment in the firmware MP table. The Wi-Fi and xHCI drivers can share a line on core 0. The ISR checks each live source and masks QuZ only when an enabled cause is pending. The driver acknowledges the cause and restores the QuZ interrupt mask. Other devices remain enabled.

The handler increments the Native Wi-Fi interrupt sequence. Foreground work handles up to eight RX descriptors per batch. QuZ uses no periodic receive timer. Startup has a 45 second cap and separate command and association deadlines. DHCP and lease expiry use the station deadlines.

The driver checks ownership once and parks for 6 ms after reset, 2.5 ms for clock initialization and 1.5 ms for MAC access. Each readiness check samples the register once.

A matching beacon arms a five-second silence deadline. Further matching beacons or validated data refresh it once per receive batch. At expiry the driver finishes the queued RX entries in batches before declaring silence. New arrivals cannot extend that queue boundary. A connected station retries on silence or a failed data acknowledgement. When scans cannot find the network, the driver releases DMA and retries after 2, 4, 8, 16 and then 30 seconds between attempts. Disconnect cancels recovery.

The dma report selects the bound adapter. QuZ tracks firmware, command, RX stream and TX channels independently. A data submission has a 750 ms deadline. Expiry takes the link offline and cancels outstanding channels. Only a verified controller halt, bus-master disable and reset permit DMA reuse. An unconfirmed stop quarantines pages until reboot. The shared DMA32 allocator checks the active cache policy. When that policy is unavailable QuZ verifies the inherited write-back mapping. A failed revocation keeps the buffer reserved until reboot.
