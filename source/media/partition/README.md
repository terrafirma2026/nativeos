# Install alongside NTFS or ext4

Boot the NativeOS ISO on BIOS or UEFI. Choose **Install and maintenance**, then press **d**.
The ISO starts its temporary Linux host in RAM and opens the local installer.
No network, second live image or intermediate reboot is needed.

**Make a verified external backup first.** Keep recovery keys available and
use reliable power. Shut down the other operating system fully. For NTFS,
disable hibernation and Fast Startup first. The installer refuses a volume
with a hibernation file, even if Windows appears shut down.

1. Check the drive path, serial, capacity and partition boundaries. Prefer
   unallocated space if you already have enough. Press **r** to rescan.
   Press **k** to keep partitions. **f** erases the drive after confirmation.
2. Select **Shrink ntfs** or **Shrink ext4** on the intended data partition.
   Enter the number of MiB to **release for NativeOS**. Leave enough space
   for files and future updates on the original system.
3. On MBR disks, review the boot warning and type **BOOT** to allow Limine to replace the previous bootstrap. Review the filesystem, partition identity and proposed size. Type
   **SHRINK** only if the details match. The last letter starts the resize.
4. After verification, check the new partition and type **INSTALL**.
   Esc at this point leaves the verified shrink in place and the gap unused.
   Keep power connected until installation and readback finish.
5. On UEFI, optionally press **b** and type **BOOT** to append NativeOS to the
   firmware menu. Remove the ISO and press **r** to restart.

For NTFS, [ntfsresize](https://manpages.ubuntu.com/manpages/tenacious/man8/ntfsresize.8.html)
schedules a check for the next Windows startup. Allow it to finish then.
You can start the installed NativeOS first.

## What the installer checks

Shrinking requires a clean, unmounted, unencrypted, MiB-aligned NTFS or
ext4 partition on a fixed SATA or NVMe disk with a spare entry. BIOS also
accepts primary MBR partitions with 512-byte sectors and empty sectors 1–62. Mounted, held, read-only and swap devices are excluded.
Use the original system's tools for encrypted volumes. Leave Windows EFI,
reserved and recovery partitions untouched.

The installer runs a filesystem preflight and checks the partition editor's
preview. It rechecks the disk identity and layout at confirmation, saves
the partition map in RAM, shrinks the filesystem first and verifies the new size.
Only then does it shorten the partition. It checks the partition table, the
kernel partition map and the filesystem before offering the exact gap.

After installation, /workspace/resize contains gpt.bin or mbr.bin, before.json and
verified.json. These are metadata records, not file backups. Until the copy
succeeds they exist only in RAM. Never blindly restore the pre-shrink partition table
over an installation. If a write or verification fails, stop and inspect
the disk before retrying.
