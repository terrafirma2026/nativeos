# Loadable HDA preview filter

The [Store](../../packages/README.md#install-a-matching-audio-driver) installs
the signed `hdafilter` program and its required volume profile. No audio
hardware starts during installation. Open Sound to detect the codec. The filter
binds only to the selected Intel HDA controller with matching Dell ALC255
wiring. Its two outputs are the speaker and headphone previews. Line out,
USB audio and capture bypass it.

The [decoder](filter.h) validates the entire program before publishing any
change. Each pin gets up to three operations in file order, packed into four
bytes including operands. Fixed-point rounding occurs after each instruction.
The [stream owner](stream.h) applies the volume ceiling, snapshots one pin by
value and dispatches each instruction once per 256-frame slice. A ramp only
touches samples in its interval. No operation can branch, request an address
or access the codec. The built-in driver retains the IRQ and DMA allocation.

Removing or replacing the package changes the next preview. A suspended fill
keeps its copy until it returns. Hardware only reads finished PCM, so unloading
the program never releases a DMA page or invalidates an in-flight callback.
Shutdown rejects new starts and cancels submission if preparation yielded to
teardown. The controller owner stops active streams under its control lock.

Run `bash check.sh` from `source` for the [host audio tests](../../tests/audio/hda_registry_test.c).
Run `bash packages/check.sh` for signed installation, repair and removal.
