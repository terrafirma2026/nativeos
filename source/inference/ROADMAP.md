# NativeOS inference and video

| Stage | Evidence |
|---|---|
| 1. Exact INT8 arithmetic | Host signed GEMM and stream tests, all 16,777,216 unsigned pair bounds. |
| 2. CPU kernels | GCC and Clang scalar and AVX2 reference comparisons with address and undefined behaviour sanitizers. |
| 3. Worker engine | Four-vCPU OVMF test with three workers, cancellation, resubmission and foreground delivery. |
| 4. Spatial operators | Independent 64-bit reference for convolution, depthwise, max and average pooling. |
| 5. Model loading | NIM1 rejection, reuse, file load, run and exclusive save in the VM. |
| 6. Image input | RGB/BGR and NV12 byte comparisons, padded rows, odd crops, worker cancellation, QEMU, i686 and ARM64 foreground tests. |
| 7. [Trained example](examples/README.md) | Dell NV12 frame, all 15,376 scores matched NumPy. Single-scale example only. |
| 8. HD 530 H.264 decode | HD 530 VCS0 hardware completion interrupt, decoded NV12 byte comparison, timeout quarantine tested on host. |
| 9. Ethernet frames | Separate 3,600-frame raw NV12 and H.264 runs on the Dell. |
| 10. End-to-end latency | 3,600 timed encode-to-reply measurements with independent box and score checks. |

## HD 530 replay with the seven-layer box model

The i5-6500T ran NativeOS on core 0 with workers 1–3. The unchanged
[benchmark sender](examples/benchmark.py) encoded the same 96 NV12 frames
20 times per build, uncapped, at QP 18. For the 1080p fixture we enlarged
each held-out 640 × 640 image to 1080 × 1080 and reflected 420 columns on
each side. This exercises full-frame decode and centre sampling, not live
capture. The receiver used `model listen avc 1920 1080 crop 420 0 1080 1080 PEER`.
Results depend on picture content and compressed size.

| Cumulative change | Decode | Map + infer + peak | Receiver median / P99 | Replies/s |
|---|---:|---:|---:|---:|
| Starting build | 6.116 | 1.119 | 8.233 / 13.178 | 104.39 |
| Pool from tiled luma | 6.115 | 1.037 | 8.071 / 12.960 | 105.84 |
| Four-window AVX2 | 6.115 | 0.571 | 7.600 / 12.500 | 113.40 |
| HD 530 clock request | 0.681 | 0.569 | 2.201 / 4.238 | 259.94 |

Times are milliseconds and medians unless labelled. Combine mapping and
inference per frame before computing percentiles. The first pool now runs
during mapping. Receiver time starts with the first accepted fragment and
ends at peak selection, before sending the reply. The short final run took
5.255 ms median and 23.184 ms P99 from sender preparation to reply.
With the separate 640 × 640 stream the final receiver median was 0.982 ms
and P99 was 1.593 ms over 1,920 replies. All short runs matched the original
boxes and scores. FFmpeg and the exported-model reference also agreed with
all 5,780 output bytes on the last 1080p frame.

After closing and reopening the decoder, 19,200 uncapped 1080p replies
over 84.475 s averaged **227.29 FPS**. No missing replies, differing
boxes or scores, decoder errors or queue drops were recorded. The package
reported 49 °C at the end. This run measured replay, not camera latency.

| Sustained 1080p, ms | Median | P99 | Max |
|---|---:|---:|---:|
| Fragment assembly and dispatch overhead | 0.952 | 2.588 | 2.771 |
| Decode | 0.681 | 1.082 | 1.100 |
| Map + infer + peak | 0.570 | 0.583 | 0.590 |
| Receiver total | 2.202 | 4.240 | 4.358 |
| Sender preparation through reply | 6.010 | 17.253 | 38.013 |

Assembly and dispatch overhead is the per-frame receiver residual after
subtracting decode, mapping and inference. Percentiles are independent.
The largest round trip included 1.963 ms inside the receiver. Its remaining
time included 3.472 ms of sender preparation and encoding, 9.064 ms waiting
to send and 23.515 ms outside the receiver between send and reply.
The measurements cannot separate network transit from host scheduling.

The HD 530 driver requests the device's reported RP0 while the decoder
is open. On this Dell `model media` showed 100 MHz on entry, a 1,100 MHz
request and a 1,050 MHz reading after replay. These are samples of the GT
clock, not continuous VCS frequency measurements. The request can increase
idle power until `model media close` restores the prior request. A decoder
fault also releases it. See the [Gen9 request units](https://codebrowser.dev/linux/linux/drivers/gpu/drm/i915/gt/intel_rps.c.html#1158)
and [frequency registers](https://codebrowser.dev/linux/linux/drivers/gpu/drm/i915/gt/intel_gt_regs.h.html#772).

### Receiving into decoder memory

The same 96 pictures were replayed 30 times per build over 1 GbE. The
receiver now scans incoming fragments during assembly and passes the slice
offset to the HD 530. This removes a full compressed-slice copy and a
1,020 KiB staging allocation. Decode time starts at dispatch. Receiver time
includes the scan under both implementations.

| 1080p, median / P99 in ms | Separate buffer | Decoder buffer |
|---|---:|---:|
| Dispatch through decode completion | 0.681 / 1.081 | 0.609 / 0.888 |
| First fragment through peak | 2.177 / 4.215 | 2.113 / 4.025 |
| Sender preparation through reply | 5.770 / 12.634 | 5.103 / 30.862 |

Throughput was 248.97 and 248.35 replies/s respectively. The longer
9,600-frame repeat averaged 176.97 replies/s with 2.109 / 4.024 ms inside
the receiver. All boxes and scores matched the software reference. There
were no decoder errors or queue drops. Of the slowest 85.227 ms round trip,
1.947 ms fell inside the receiver. These runs show a receiver improvement
without establishing an end-to-end speedup. A separate 2,880-frame run
with the build tools idle measured 2.108 / 4.025 ms inside the receiver
and 6.191 / 30.883 ms from sender preparation through reply.

Assembly and dispatch took 0.953 ms median in the repeat. For comparison,
transmitting the bytes after the first fragment at line rate takes an
estimated 0.952 ms median with 1,400-byte chunks and 82 bytes of framing
per chunk, including the interpacket gap.

## Full HD receiver and CPU measurements

The [1080p example](examples/README.md#full-desktop-or-1080p-file) decodes
1920 × 1080 on the HD 530 and samples a 1080 × 1080 centre crop directly
from tiled NV12. The three workers process the 640 × 640 input. Core 0
handles NativeOS, networking and completion events.

Two uncapped runs used the same 12 synthetic 1080p frames repeated 100 times
each. Both matched all 1,200 reference boxes and scores. The final decoded
3,110,400 bytes and 15,376 scores matched FFmpeg and NumPy on the new build.

| Dell measurement | Single-window convolution | Four windows per weight block |
|---|---:|---:|
| Inference through peak, median | 1.087 ms | 0.197 ms |
| Inference through peak, P99 | 1.509 ms | 0.217 ms |
| HD 530 decode, median | 5.779 ms | 5.779 ms |
| First chunk through peak, median | 7.217 ms | 6.319 ms |
| Matching replies per second | 134.00 | 149.04 |

The second build also folds the 5 × 5 pool bounds and divisor into the
generated code. Both runs use the 16-row AVX2 score projection. The median
inference interval fell from 860,855 to 156,257 TSC ticks. These measure
elapsed time across workers, not a sum of core cycles or retired instructions.
The 640 × 640 file regression returned 2,400 correct results over 48
reference frames in 4.187 s (573.15 FPS). Its median round trip was 3.220 ms.

## Live 1920 × 1080 desktop

The Ryzen PC captured Windows output 0, converted it to 8-bit NV12 and
encoded each picture on the RTX 4080 SUPER. In an initial run the receiver
stopped after 4,306 replies when a completed picture reported zero blocks.
The HD 530 now writes both status registers into memory before publishing
completion. The driver still rejects an incomplete picture.

The final uncapped run returned **7,200 of 7,200 replies in 74.988 s
(96.02 FPS)** with zero partial frames, gaps, queue drops or decode errors.
The 60 Hz desktop can repeat pictures. Desktop content changes compressed
size and decode time, so compare CPU changes on fixed inputs above. A
separate in-memory check matched all 12 live boxes and scores against FFmpeg
and NumPy. The example reports a peak even on a desktop with no face.

| Stage (ms) | Median | P99 | Worst |
|---|---:|---:|---:|
| PC capture through NVENC packet | 7.311 | 11.948 | 26.469 |
| Encoded packet waiting to send | 0.371 | 10.383 | 25.600 |
| HD 530 decode | 7.297 | 8.464 | 8.516 |
| Centre crop and resize | 0.161 | 0.170 | 0.173 |
| INT8 inference through peak | 0.197 | 0.206 | 0.221 |
| Dell first chunk through peak | 9.071 | 11.195 | 11.533 |
| PC capture start through reply | 16.988 | 33.516 | 57.078 |

Each row has its own distribution. The sender receives replies while a
single encoder worker prepares the next picture. It never queues a second
request on the wire. All Dell intervals stayed below 16.67 ms. Across the
full path 4,213 exceeded that interval. The worst round trip spent 4.740 ms
on capture and encoding, 22.385 ms waiting to send and 8.811 ms on the Dell.
Transport, host wake-up and other unmeasured work accounted for 21.142 ms.
The package reported 45 °C with thermal status clear at the end.

## Dell frame test

Core 0 ran NativeOS and cores 1–3 ran the prepared plans. The same 640 × 640
limited-range NV12 frame contained a held-out face crop at (375, 180) on
a neutral background. The strongest response was 255 at (375, 180), 25 × 25.
The independent reference used integer NumPy window sums and matrix products.
Both builds returned identical grids.

Ten batches of 101 submissions each averaged 1.650 ms per frame initially,
then 0.923 ms after grouping unpadded luma pooling and copying whole filter
rows. Mapping took 0.112 ms. Times include dispatch through peak search,
excluding file I/O, transport and decoding. These are batch means, not tails.
The [scalar dense timing issue](README.md#open-performance-issue-on-the-dell) remains open.

## Ethernet check

A Windows PC replayed the same held-out NV12 fixture at 60 Hz via UDP.
NativeOS assembled and processed 3,600 of 3,600 frames in a one-minute run.
The counters recorded no incomplete frames, sequence gaps or worker rejections.
Mean time from dispatch to peak was 0.930 ms. The final 15,376 bytes matched
the reference. This measures raw input and a repeated scene. It excludes source
capture, encode, packet transit and hardware decode.

## Uncapped throughput

The [sender](examples/benchmark.py) has no fixed frame rate by default.
It encodes the next picture during the current Dell request and sends it
when the reply arrives. The first uncapped serial test returned 2,400 correct
results in 7.432 s (323 FPS). Overlapping encoding with reception returned
**28,800 correct results in 69.841 s (412.36 FPS)** with zero receiver gaps,
queue drops or decode errors. The 69 full one-second bins held 306–439 replies
each, with a median of 420. This is measured throughput for the 640 × 640
example below. It does not establish a hardware maximum.

The Dell spent 2.113 ms median from first chunk to peak (2.464 ms P99).
Its mean of 2.133 ms accounts for 88% of wall time. The largest component
was hardware decode at 1.150 ms median. The PC received a result every
2.261 ms at the median. Per-frame latency including preparation and waiting
to send was 4.473 ms median, 10.231 ms P99 and 69.514 ms maximum.
The final frame and score grid matched software decode and NumPy exactly.
Package temperature was 47 °C at the end.

## 640 × 640 file playback and end-to-end timing

The sender was a Windows PC with an RTX 4080 SUPER. PyAV fed NV12 from a file
to NVENC, then sent an independent H.264 IDR picture over wired Ethernet for
each frame. The Dell ran NativeOS 21.19 directly on the i5-6500T. Core 0 ran
the system, network and GPU completion handling. The HD 530 decoded to tiled
NV12 and cores 1–3 mapped luma and ran the CPU detector. The Dell returned
one peak box and score to the sender. No camera or screen capture is timed.

The [example](examples/README.md#hardware-h264-round-trip) repeats 48 positions
of one held-out crop on a neutral background 75 times. At 60 Hz, all 3,600
requests returned matching boxes and scores in 59.991 s. No partial frames,
gaps, queue drops or decoder errors were reported. The [independent check](examples/reference.py)
re-encoded the 48 inputs on the same PC and used FFmpeg software decode plus
NumPy integer arithmetic. All 614,400 NV12 bytes and all 15,376 score bytes
of the last frame matched. This measures a controlled workload. The model
has one scale and always returns the peak, including on an empty scene.

| Interval in ms | Median | P99 | Maximum |
|---|---:|---:|---:|
| PC frame preparation | 0.116 | 0.347 | 0.519 |
| NVENC call and packet copy | 2.884 | 4.971 | 6.327 |
| Dell decode submission through completion | 1.150 | 1.152 | 1.154 |
| Direct tiled luma mapping | 0.145 | 0.153 | 0.154 |
| Three-worker inference and peak selection | 0.816 | 1.169 | 1.368 |
| Dell first chunk through peak | 2.114 | 2.471 | 2.664 |
| Remaining transport and wake time | 0.141 | 6.236 | 22.019 |
| PC preparation through matching reply | 5.288 | 11.346 | 28.837 |

Each row uses its own distribution. Dell intervals use its reported tick
rate (792,001,549 Hz). The PC measures round trips using its monotonic clock.
The CSV's `encode_ms` includes preparation. Subtract `prepare_ms` for the
encoder call and packet copy. New runs also record `ready_wait_ms`, the
time from encoded packet availability to transmission. The residual subtracts
encoding, ready wait and receiver time from the round trip. It includes the socket send, transit,
work outside the Dell timestamps and PC wake-up. `send_ms` is a diagnostic
subset which can overlap receiver work. These clocks cannot identify one-way delay.

15 round trips exceeded 16.67 ms. Including the PC's start lateness relative
to the planned cadence, 20 replies missed that frame deadline. All 15 long
round trips spent the largest share in the residual. The slowest frame took
4.703 ms to prepare and encode, 2.116 ms on the Dell and 22.019 ms elsewhere.
The Dell package reported 45 °C with thermal status clear at the end.

A separate Windows-only receive-timeout experiment returned another 3,600
correct replies. The receiver median stayed at 2.114 ms. Round-trip median
was 4.512 ms and P99 was 11.786 ms, with 12 over 16.67 ms. Encoder timings
also changed between runs. The portable sender remains the default because
the trial showed no clear P99 benefit.

## What was exercised

The host suite reported 350 PASS lines. For the unrelated RGA fixture the
local harness linked libfdt and supplied the RK3588 device tree instead of
the default packet capture. GCC and Clang also ran the inference, reassembly,
AVC and video-ring tests under address and undefined-behaviour sanitizers.
The ring test covers IRQ completion, occupied resources and retaining DMA
pages after a timeout. The physical board exercised real IRQs and ring wraps.

The x86-64 VM ran the file and worker tests. Freestanding i686 and emulated
Cortex-A72 runs exercised the foreground model, spatial and image paths. The
production x86-64, i686, Raspberry Pi 4 and Orange Pi 5 Plus targets compiled
and linked without the benchmark flag. No ISO was repacked. Physical evidence
is limited to the Dell and the named sender. Other GPUs need their own decoder.

The driver follows Intel's Skylake [command reference](https://cdrdv2-public.intel.com/685844/intel-gfx-prm-osrc-skl-vol02a-commandreference-instructions.pdf),
[command stream programming](https://cdrdv2-public.intel.com/685887/intel-gfx-prm-osrc-skl-vol06-command-stream-programming.pdf)
and [media engine reference](https://cdrdv2-public.intel.com/685889/intel-gfx-prm-osrc-skl-vol08-media-vdbox.pdf).
