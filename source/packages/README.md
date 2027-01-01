# Native Store

Open **Store** to install Elapsed, Counter, the Dell ALC255 audio profile
or the HDA preview filter. **Open** starts Elapsed and **Edit** opens Counter
in Notepad. Running timers keep their version until closed. Removing Elapsed
restores the built-in version. Keep your documents outside `/workspace/.native-apps`.
Live sessions use RAM, so copy out anything you want to keep before rebooting.

## Manage TinyCC offline

Default builds install [TinyCC](../dev/tiny/README.md) automatically in a
fresh workspace. Select **Store â†’ TinyCC** and press **Enter** to open
Notepad. **Delete** removes the workspace package. **I** reinstalls it
from the compressed copy in the EFI image, even without a catalogue or
network connection. Removal persists on installed systems.

In Console or authenticated SSH, use `store list`, `store remove tinycc`
and `store install tinycc`. The signed catalogue controls the other four
entries. TinyCC always comes from the running Native build.

## Install an update

Use **Download** or press **U** on builds with online refresh enabled to
fetch the [signed catalogue](https://terrafirma2026.github.io/nativeos/catalog/native.cat)
published from [terrafirma2026/nativeos](https://github.com/terrafirma2026/nativeos/blob/main/docs/catalog/native.cat).
For an offline transfer, copy the single `native.cat` file to the root of a
USB drive, or upload it to `/workspace/native.cat` via an existing SFTP session.
Choose **Import** or press **R**. The Store checks `/usb/native.cat` first and
supports read-only media. If the USB file is invalid, remove it before importing
from Workspace. After verification, choose **Install** or **Update** for each
item. Downloading a catalogue leaves the installed versions unchanged.

The local Console and authenticated SSH sessions support the same packages.
`store refresh` reads the USB or Workspace file.

```text
store list
store refresh
store install elapsed
store install counter
store install hdafilter
store update alc255
store remove hdafilter
store remove alc255
```

## Install a matching audio driver

Select an Intel HDA controller in **Settings â†’ Devices**. A candidate has
a **Store** button and the **S** shortcut. Either opens the filter row without
probing the codec or starting a stream. Press **I** once to install the filter
and the required ALC255 profile. Open **Sound** to identify the codec. If the
controller, codec and Dell wiring match, Devices lists **Intel HD Audio + HDA
Filter**. Each new preview automatically uses the filter for the selected
speaker or headphone route. USB audio, line output and microphone capture
stay unchanged. On other systems the package remains inactive.

The profile sets separate speaker and headphone volume ceilings. The
[filter driver](../drivers/audio/filter.h) interprets a signed program to
shape preview samples as the HDA driver builds its DMA buffer. Generation 4
fades the speaker signal in over 512 samples and the headphone signal over
1,024 samples. Both fade out over 512 samples at 48 kHz. Updates and removal
affect the next preview. An active preview keeps a copy of its envelope.

The manager resolves signed dependencies before the first write. Each
prerequisite is verified and saved independently before the consumer.
If installation stops halfway, a verified prerequisite can stay installed.
Retry the consumer. Removing a required package is blocked until all of its
consumers have been removed. If a required payload disappears, the driver
stays inactive. Use **Repair** on its Store row with a current catalogue to
restore a missing file. A conflicting file requires manual inspection.

## Verify or fetch a tagged release on a host

Run from `source` with Python 3.10+ and `cryptography`. Use the trusted
source revision for the OS or supply its public header with `--root FILE`
before the subcommand. Choose a tag with a `native.cat` release asset and a
minimum generation from a trusted release announcement. Keep the staging
directory across downloads for comparison with the last accepted version.

```sh
python3 -B packages/catalog.py verify packages/seed/native.cat --minimum 4
python3 -B packages/catalog.py fetch "$TAG" "$STAGING/native.cat" --minimum "$MIN_GENERATION"
python3 -B packages/catalog.py verify "$STAGING/native.cat" --minimum "$MIN_GENERATION"
```

`fetch` uses `https://github.com/terrafirma2026/nativeos/releases/download/<tag>/native.cat`
with host TLS validation. It restricts redirects to the listed GitHub HTTPS
hosts, reads at most 6,657 bytes to detect overflow and rejects bundles larger
than 6,656 bytes. It checks signed metadata, freshness, digests, reviewed
Elapsed bytes, driver instructions and dependencies before replacing the local output.
An existing signed file provides a generation and version floor even after
expiry. The device also validates Counter with its bounded C compiler.
On x86-64, press U in Store to request the same Pages mirror after Live starts.
Publication to Pages and GitHub Releases is a separate release step.

## Trust and compatibility

The bundled generation 4 catalogue includes Elapsed v2, Counter v1, ALC255 v1 and
HDA Filter v1. The 21.1 generation 3 catalogue remains available in
`docs/catalog/native-21.1.cat`. Its signed receipts and compact catalogue are
accepted from 21.2 onward, subject to the usual version and generation checks.
The seed is valid from January 1, 2026 UTC until January 1, 2029 UTC, exclusive.
A missing clock, future issue time or expired catalogue prevents fresh import
and installation. Verified installed packages remain usable after expiry.

Native 21.0 has a separate bootstrap public key. Its signing key was discarded.
Its original catalogue is archived as `docs/catalog/native-21.0.cat`. To use
it on 21.0, rename a copy to `native.cat` before importing. Native 21.2 accepts
existing 21.0 receipts only for the exact archived manifest and rechecks the
app bytes. The old key cannot authorize downloads. Install the 21.2 OS image
to use new catalogues. Future owner key changes also require an image update.

NCATv3 contains a 352-byte manifest, a 64-byte Ed25519 signature over it and
four payloads in fixed order. The device checks the generation, dates, versions,
sizes, SHA-256 hashes, package kinds, architecture, ABI, services and dependency
bits. Bit `i` requires at least the version of row `i` in the consumer's signed
manifest. Equal versions require the same digest. Host policy permits only the
HDA filter to depend on row 2. The resolver rejects missing rows, out-of-range
bits and cycles. NCATv2 omits the fourth row and has a 272-byte signed header.

* `elapsed` contains up to 4,096 bytes of x86-64 object code. The device requires
  a byte-for-byte match to the appropriate built-in object or the reviewed v2
  pin in `packages/seed/elapsed_pin.h`. The packer always uses that v2 pin.
  The build checks ELF sections, symbols and ABI for each pin. The Store
  keeps separate references for the installed and available versions. At
  launch Native checks the complete pin, ABI and code bounds, then copies
  the approved instructions into a private page. A new executable needs
  independent approval, new pins and a new image.
* `counter` contains up to 2,048 bytes of C source for the bounded evaluator.
* `alc255` is exactly 32 bytes. The record starts with `NHA255v1`, then four
  little-endian 32-bit IDs for Intel HDA `a2f08086`, class `04030000`, Dell
  subsystem `07a31028` and codec `10ec0255`. Two bytes give speaker and
  headphone caps, followed by six zero bytes. The only allowed pairs are
  `quiet` (30%, 20%) and `soft` (20%, 15%). The built-in driver independently
  checks the controller, class, codec, five-pin combo wiring and selected
  output pin (`14` or `21` hex). Other devices, line output, USB and microphone
  capture are unchanged. The record provides no commands, registers, executable
  code, firmware, addresses or DMA settings. Installation cannot start audio.
* `hdafilter` requires service bit 2 (HDA preview) and dependency bit 2
  (ALC255). It starts with the eight bytes `NHAF01\r\n`, then one or more
  four-byte instructions. The first byte selects fade in (1), fade out (2)
  or attenuation (3). The second selects speakers (1), headphones (2) or both
  (3). The third holds the fade exponent (6 through 12, in samples as a power
  of two) or a gain of 1 through 127 divided by 128. The last must be zero.
  The decoder rejects unknown operations, duplicate operations for a pin and
  programs larger than 64 bytes. No instruction can increase gain, branch,
  touch memory addresses or issue device commands. The built-in HDA backend
  retains ownership of the controller and all DMA buffers.

The x64 UEFI installer checks the catalogue signature, payload digests and
package formats before writing to the selected partition. At startup and on
each installation the Store checks the signed catalogue again. It stages,
closes and reads back files before activation. It alternates
catalogue copies and receipts containing signed manifests under
`/workspace/.native-apps`. Startup recovers the newest intact installation
it can verify. A newer signed receipt with a damaged payload still sets a
rollback floor. Removal records the change before unlinking the exact active
payload. Edited copies, user files and older inactive versions may remain.
Resetting the workspace and clock can defeat local rollback history. Keep
separate backups, particularly for FAT volumes.

## Issue a subsequent release

Use the existing owner signing account. The Windows helper needs `pywin32`
and `cryptography`. The signer file is protected by
[Windows DPAPI](https://learn.microsoft.com/en-us/windows/win32/api/dpapi/nf-dpapi-cryptprotectdata)
in current-user scope. Keep it outside Git with access limited to that user.
Protect the Windows profile and its recovery material. The encrypted file
alone may be unusable after losing the user profile or moving to another PC.
Code running as that user can request decryption. Run only reviewed tools on
the signing host. Neither the private key nor the DPAPI file belongs in the
repository, ISO, release assets or CI.

In PowerShell, set `$Vault` to the existing protected file and `$Stage` to an
empty output directory. This example issues generation 5 with the softer
audio preset and unchanged app bytes. Seed the output with the last released
catalogue so the tool can check generation and version history.

```powershell
$Out = Join-Path $Stage 'native.cat'
if (Test-Path -LiteralPath $Out) { throw 'Select a fresh staging directory' }
Copy-Item -LiteralPath packages/seed/native.cat -Destination $Out
python -B packages/catalog.py pack --dpapi $Vault --generation 5 --days 90 --counter dev/examples/counter.c --counter-version 1 --profile soft --profile-version 2 $Out
if ($LASTEXITCODE) { throw 'Signing failed' }
python -B packages/catalog.py verify $Out --minimum 5
if ($LASTEXITCODE) { throw 'Verification failed' }
```

To select a new preview program, add `--filter PATH --filter-version 2`.
For later releases advance the generation even for validity renewals. Keep
published versions immutable and increment the corresponding version on
every payload change. Choose 1â€“365 days of validity. Keep the example and
expected result test in sync if changing Counter. Update `packages/seed/native.cat`
and `../docs/catalog/native.cat` with identical verified bytes. Run the
checks below and test the image before releasing the file as `native.cat`.

**Only for a new independent owner**, generate a new protected file and public
header once with `python -B packages/catalog.py --root "$Stage/release.h" owner-init "$Vault"`.
This refuses to overwrite existing files. Use `--root "$Stage/release.h"`
for packing and verification, and a fresh destination for the first catalogue.
Verify the public header through a trusted channel before incorporating it in
`packages/release.h` and rebuilding the OS. Independent offline PEM signers
can use `pin` with their public PEM and `pack --key` on that offline host.
The Windows helper does not export a plaintext private key.

## Local checks

```sh
bash packages/check.sh
```

The suite builds the local app objects and C verifier, compares the seed and
Pages copy, and tests the Store under ASan and UBSan in a temporary workspace.
Download responses are mocked and test signing keys exist only in memory.
The main native checks also exercise simulated audio hardware and Store UI
actions. On a Linux host with TUN and network namespace permissions, run
`unshare --net bash services/console/check.sh` after building the same release
library to check the SSH command path in an isolated network namespace.
