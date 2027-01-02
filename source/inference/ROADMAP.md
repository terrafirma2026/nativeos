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
| 8. HD 530 H.264 decode | Pending hardware proof. |
| 9. Ethernet frames | Raw NV12 passed on the Dell. Compressed input is pending. |
| 10. End-to-end latency | Pending encoded video input and measured decode. |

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
