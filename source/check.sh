#!/bin/bash
set -eu
cd "$(dirname "$0")"
mkdir -p build
bash version.sh build
bash apps/build.sh build
bash dev/check.sh
bash network/https/build.sh build --test
gcc -std=gnu11 -I. -O2 -Wall -Wextra -Werror tests/console/offload.c boot/x86/stack.S -o build/offload_test
build/offload_test
P=${EFI_PREFIX:-/usr}
I="$P/include/efi"
gcc -I. -O2 tests/network/samples.c -o build/sample
build/sample > build/regression.pcap
gcc -std=gnu11 -I. -O2 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -fsanitize=undefined,address -no-pie tests/wifi/quz.c -o build/quz_test
build/quz_test
# Host tests follow the same subsystem layout as the source. The VM
# harness and the capture generator have separate entry points.
for src in tests/*/*_test.c; do
  [[ $src == tests/vm/* ]] && continue
  t=${src##*/}
  t=${t%.c}
  # Driver tests include native.c. Discard unreachable UI callback tables
  # before ASan registers globals so isolated tests need no storage or EFI stubs.
  flags=()
  case "$t" in
    dwc2_test|dwc3_test|device_registry_test) flags=(drivers/usb/device/registry.c);;
    radio_test|iwl_transport_test|codec_test|hda_registry_test|usb_audio_test|ring_test|mouse_ring_test|endpoint_test|topology_test|multiplex_test|io_test|cache_test|latency_test) flags=(-flto);;
  esac
  gcc "${flags[@]}" -I. -Ibuild -I"$I" -I"$I/x86_64" -DGNU_EFI_USE_MS_ABI -O2 -fshort-wchar \
  -ffunction-sections -fdata-sections -Wl,--gc-sections \
  -fsanitize=undefined,address -no-pie "$src" -o "build/$t"
  "build/$t" build/regression.pcap
done
bash sdk/check.sh --suite
