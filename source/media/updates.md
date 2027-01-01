# NativeOS desktop updates

BIOS and both UEFI modes use the same release. A release updates the two
desktop ELFs together. It leaves Limine, the catalogue, console key,
workspace and other partitions in place. Use the Store for app updates.

## Build a release

Follow the [build guide](../../GUIDE.md#build-nativeosiso). From
`source`, build without `NATIVE_UPDATE_MANIFEST`. Keep both
`build/native-ia-32.elf` and `build/native-x86-64.elf` unchanged.
Pick a generation greater than every previous release.

```sh
bash build.sh
python3 -B media/update.py prepare build build/message.bin --generation 21030001
```

Have the release owner sign the exact 272-byte message offline with the
Ed25519 key corresponding to `packages/release.h`. Return only the 64-byte
detached signature. Keep the signing key outside the repository and media.

```sh
python3 -B media/update.py attach build build/message.bin build/signature.bin build/Update.sig
NATIVE_UPDATE_MANIFEST=build/Update.sig bash media/pack.sh --pack-only
```

Alternatively the Windows release owner can use `media/update.py sign build
build/Update.sig --generation 21030001 --vault <external-vault>` before
repacking. Publish only the final ISO. To test on disposable VM disks,
set `NATIVE_BASE_ISO` to an unsigned development ISO of the new layout and
run `python3 media/check-update.py build/NativeOS.iso`. Set `NATIVE_NEXT_ISO`
to a later signed ISO to exercise both slots.

## Activation and recovery

The NUPD02 manifest contains one generation and the lengths and BLAKE2b
digests of both desktop files, in IA32 then x86-64 order. The temporary
Linux installer checks the detached signature before accepting an update.
It stages both files in the inactive A or B directory and publishes the
manifest last. Only after readback does it replace the preferred menu at
`/boot/limine/limine.conf`. Limine checks the selected signed payload
against the digest in that menu. The original `/boot/limine.conf` and
desktop files remain in place.

Choose **Original NativeOS (recovery)** at startup to boot the initial
desktop once. For a persistent change, use **Install and maintenance**
on the ISO and press **r**. Rollback selects the preceding available
generation or the original desktop. A broken update can require manual
recovery. Keep backups. FAT has no journal and the local menu is writable.
This is not Secure Boot or hardware-backed rollback protection.

The previous EFI-only layout uses a different loader and update format.
Keep that installation intact until you have backed up its data and tested
a new installation on separate space. The new updater does not convert it.
