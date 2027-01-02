# NativeOS inference

[Ten stages and measurements](ROADMAP.md) · [Train a detector and stream video](examples/README.md)

NativeOS applications linked into the system can use the [public C API](../sdk/inference.h). The engine uses NativeOS pages, worker mailboxes and foreground events. It has no scheduler, device registry or background job of its own. Dynamically loaded programs do not yet have an inference binding.

For variable-size boxes, see the [single-class luma trainer](examples/boxes/README.md).

## Video path

```text
Detected GPU → registered AVC decoder → model media open
                                        ↓
UDP fragments or file → decoder input → hardware decode
                                        ↓ completion interrupt
                          NV12 surface → crop and map → INT8 workers → peak
```

Call `decoder_register` with a [FrameDecoder](../drivers/video/decoder.h)
from the platform's driver startup after device discovery. The first
matching built-in provider serves one stream. Its probe uses the existing
device binding. Opening may start asynchronously. The driver keeps its
buffers until close confirms DMA has stopped, even after a timeout.
The [HD 530 driver](../drivers/gpu/intel/video.h) is the current provider.
Raw frames and tensor jobs work without a hardware decoder.

The mapper and decoder share the [Y-tile layout](../drivers/video/layout.h).
The mapper prepares byte offsets once and reads luma directly. Only colour
output from NV12 needs a chroma row table (four bytes per output row).

For NV12 input followed by a complete 4 × 4 luma average with stride 4
and at least one more layer, the frame path samples directly into the
first pool's output. Each sample still goes through the original transfer
table before averaging. At 640 × 640 this skips a 400 KiB write and read
and one worker dispatch. The scratch banks remain available for ordinary
tensor submissions. Other image layouts keep the separate mapping pass.

Dense layers and four-window convolutions share the [AVX2 dot product](avx2.h).
For complete windows with safe weight pairs and full 16-channel output blocks,
5 × 5 luma filters pack four windows when the output width divides evenly by
four. The 3 × 3 path reads rows in place for 4–32 input channels in multiples
of four. Short groups discard inactive lanes without reading beyond the image.
See the [Dell replay measurements](ROADMAP.md#hd-530-replay-with-the-seven-layer-box-model).

## Quantised arithmetic

Dense and convolution layers map unsigned bytes to unsigned bytes. Store signed weights in output-major order. The optional signed 32-bit bias is in accumulator units.

```text
acc[j] = bias[j] + sum((input[k] - input_zero) * weights[j][k])
out[j] = clamp(round(acc[j] / 2^shift) + output_zero, 0, 255)
```

Rounding breaks ties toward positive infinity. A zero output offset implements a rectified output. Adjacent widths and zero points must agree. Applications choose how to convert input data and interpret the output.

## Load a model

The desktop Console and operator SSH session share one prepared model. To try a three-layer example, compile this small host program from the `source` directory and run it in an empty directory. It writes the [same model used in the VM test](../tests/cpu/model_fixture.h).

```c
#include <stdio.h>
#include <stdint.h>
#include "tests/cpu/model_fixture.h"
static int save(const char *name, const uint8_t *data, size_t n) {
    FILE *f = fopen(name, "wbx");
    if (!f) return 1;
    size_t written = fwrite(data, 1, n, f);
    return fclose(f) || written != n;
}
int main(void) {
    const uint8_t input[] = {11, 12, 13, 14};
    return save("demo.nim", model_example, sizeof model_example)
        || save("input.raw", input, sizeof input);
}
```

Copy both files to `/workspace`. In NativeOS, run the following commands one at a time.

```text
model load /workspace/demo.nim
model run /workspace/input.raw
model result
model save /workspace/output.raw
model close
```

Wait for `model result` to show `Output bytes 2 | 116 93` before saving. It previews up to 16 bytes. Save writes the full output to a new file. Use another `model run` with a different input to reuse the prepared weights, scratch and I/O buffers. To stop a run, use `model cancel` and wait for completion before closing. A failed load leaves the last successful model in place.

The default runs foreground tiles on any supported CPU. On x86-64, `model load 14 /workspace/demo.nim` selects cores 1–3 with a decimal bit mask. Bit 0 is reserved. The console applies a separate 64 MiB limit to the file, the prepared plan before I/O and the combined input and output sizes. During replacement the previous plan stays live until the new one succeeds.

The Console uses one persistent allocation. It places the input and output in the two alternating work buffers and grows them only where necessary. For even layer counts, the final output follows the input in the same buffer. The regions stay disjoint so a rejected input leaves the previous result available. A file snapshot also occupies memory during loading. Applications using the C API still provide their own input and output storage.

Linked C applications can use `native_infer_load(path, limit, &info, workers, scalar)` or `native_infer_decode(bytes, size, &info, workers, scalar)`. Both return a prepared plan and fill `NativeModelInfo` on success. Load snapshots the file in 32 KiB chunks and releases the snapshot after packing. The byte limit applies separately to the file and page-rounded plan. Submit raw unsigned H × W × C bytes using the same callback API below.

### NIM1 file layout

All integers use little-endian byte order. Concatenate the header and layer records without alignment padding or trailing bytes. The extension is conventional. The loader checks the file contents.

| Record | Fields in byte order |
| --- | --- |
| Header, 20 bytes | ASCII `NIM1`, u16 layer count, u8 input zero point, u8 output format, u32 width, u32 height, u32 channels |
| Layer, 24 bytes | u8 operation, u8 right shift (0–31), u8 output zero point, u8 bias flag (0 or 1), u32 outputs, then eight u16 values for kernel width, kernel height, stride X, stride Y, left, top, right and bottom padding |
| Optional bias | One signed i32 per output channel, present only when the flag is 1 |
| Weights | Signed i8 in the spatial layer order below. Pooling has no payload. |

Output format 0 keeps the original tensor behaviour. A one-channel spatial output
uses the receptive field of the peak cell as its box. Format 1 declares five
interleaved bytes per cell with output zero point 128. In order, these are the
score, X and Y centre offsets, width and height. An offset of 128 is zero,
with four units per input pixel. Sizes are unsigned input pixels with a minimum
of one. The centre starts at the centre of the cell's receptive field. Round
the corrected top-left coordinate to the nearest integer (ties toward positive
infinity), then clip to the image. A fully outlying axis collapses to its nearest
edge pixel. Format 1 requires zero left and top padding. Use valid windows so
the receptive field fits the input. Other format values are rejected.

Both formats return the first maximum score in row-major order. A low score
is still a peak. Applications decide the acceptance threshold. Existing NVR1
replies carry the selected box in model input pixels.

Operations are 1 for convolution, 2 for depthwise convolution, 3 for max pooling and 4 for average pooling. Only convolution sets the outputs field. Depthwise uses the incoming channel count. Pooling requires zero shift, output zero field, bias flag and outputs. Encode dense rows as a 1 × 1 convolution with unit strides and input shape (width 1, height rows, channels inputs). Each layer consumes the previous layer's output. Branching graphs and model conversion are outside this format.

## A two-input model

```c
#include "sdk/inference.h"

static NativeInference *model;
static uint8_t input[2] = {12, 5}, output[1];

static void finished(void *context, int status) {
    (void)context;
    // On INFER_OK, output[0] holds 7. Handle the result here.
    (void)status;
    native_infer_release(model);
    model = NULL;
}

int start_model(void) {
    if (model) return INFER_BUSY;
    const int8_t weights[] = {1, -1};
    const NativeDense layer = {
        .inputs = 2, .outputs = 1, .weights = weights
    };
    model = native_infer_prepare(&layer, 1, 1, 0, 0);
    if (!model) return INFER_INVALID;
    int rc = native_infer_submit(model, input, sizeof input,
                                 output, sizeof output, finished, NULL);
    if (rc != INFER_OK) {
        native_infer_release(model);
        model = NULL;
    }
    return rc;
}
```

## Spatial layers

`native_infer_prepare_2d` accepts a chain of `NativeLayer` descriptions. Input and output are contiguous unsigned bytes in height, width, channel order. Pixel channels are adjacent. A shape carries the tensor's zero point. Each layer inherits the previous output shape. Preparation returns the final shape and copies all weights and biases.

| Operation | Weights in memory | Output |
| --- | --- | --- |
| `INFER_CONV` | [output][y][x][input] | Set `outputs` to the desired channel count. A 1 × 1 filter with unit strides uses the dense kernel at each pixel. |
| `INFER_DEPTHWISE` | [channel][y][x] | One filter per input channel. Leave `outputs` zero. |
| `INFER_MAX_POOL` | None | Maximum valid value in each channel. |
| `INFER_AVG_POOL` | None | Mean of valid values per channel, rounded to nearest with ties upward. |

Both strides and kernel dimensions must be positive. Each padding side must be smaller than the corresponding kernel dimension. Compute each output dimension as `1 + floor((input + pad_before + pad_after - kernel) / stride)`. Convolutions use the input zero point outside the image and apply the filter without flipping it. Pooling ignores padded pixels and preserves the input zero point. Leave all pooling filter fields zero.

```c
#include "sdk/inference.h"

// 32 × 32 RGB to 16 × 16 × 16, with a 3 × 3 convolution and 2 × 2 pooling.
NativeInference *prepare_features(const int8_t weights[16*3*3*3], NativeShape *out) {
    const NativeLayer layers[] = {
        {.op=INFER_CONV, .width=3, .height=3, .stride_x=1, .stride_y=1,
         .left=1, .right=1, .top=1, .bottom=1, .outputs=16,
         .weights=weights, .shift=8, .output_zero=128},
        {.op=INFER_MAX_POOL, .width=2, .height=2, .stride_x=2, .stride_y=2}
    };
    return native_infer_prepare_2d(layers, 2, (NativeShape){32,32,3,128}, out, 0, 0);
}
```

Submit the prepared model with the same callback API as the dense example. This example takes 3,072 input bytes and writes 4,096 output bytes. General convolutions reserve up to 1,024 bytes of patch storage per lane and reuse it across layers. Depthwise and pooling operate directly on input pixels. Large kernels resume in slices of at most 1,024 input bytes for convolution or 1,024 window positions for depthwise and pooling.

## Camera and video input

Prepare a `NativeImage` once with `native_image_prepare(frame, input_shape, mask, scalar)`.
Submit it just like a model. The input is one byte-addressed buffer with row pitches.
The output is a contiguous U8 tensor suitable for direct submission to the model.
The image plan stores two axis maps and a 256-byte quantisation table. Each tile
writes up to 128 pixels. There is no full-size converted frame or per-frame allocation.

Choose RGB24, BGR24, or limited-range NV12 (BT.601 or BT.709). Set the UV offset
and pitch in bytes for NV12. The first sample of each UV pair is U. Crop coordinates
are absolute and may be odd. The nearest source sample for output index i is
`start + floor((i + 0.5) * crop_size / output_size)`. One-channel NV12 output
expands video luma directly. RGB luma uses weights 77, 150 and 29 divided by 256.
Three-channel output is always RGB. Each converted byte becomes
`clamp(round(value * gain_q8 / 256) + output.zero, 0, 255)`. For raw pixels set
gain to 256 and the image output offset to 0. The model separately subtracts its
input zero point during inference.

## Execution and ownership

- Prepare once from the foreground. Preparation is synchronous and scales with weight count. It validates shapes and INT32 bounds, folds input offsets into the bias and packs weights. The caller may then discard the source arrays.
- The model uses one allocation. Worker state and scratch buffers grow from the start. Packed filters and their biases grow back from the page boundary at the end. Each starts on a 64-byte boundary. This keeps the first filter's position independent of worker count and scratch size within a page.
- The worker mask uses logical CPU numbers. Zero runs bounded foreground tiles on all architectures. On x86-64, bits 1 through 63 select online workers. For example, `0x0e` selects cores 1–3. Core 0 retains foreground work. The engine never silently reassigns a requested core.
- Submit one request at a time across the engine. Keep input, output and callback context alive until completion. Input and output must be disjoint. A rejected submission produces no callback. A worker becoming busy between layers reports `INFER_BUSY` through the callback. Only consume output on `INFER_OK`.
- A standard tile spans one row, 16 output columns and up to 1,024 inputs. With up to 256 aligned inputs and full output blocks, AVX2 can share weights across four rows or, on multiple workers, five. The five-row tile covers at most 20,480 multiply-accumulates. Each worker owns a contiguous range of tiles. Where the rows divide evenly, it reuses a packed weight block across up to eight tiles before advancing to the next columns.
- Foreground execution advances one tile per turn. A worker can group up to eight tiles when idle, checking for cancellation, device work and speed requests between tiles. An outstanding local timer or a serviced device queue limits the turn to one tile. Workers signal completion through their existing reply interrupt. The foreground dispatches the next layer or application callback.
- Reuse a prepared model by submitting again from the callback. Cancellation takes effect at tile boundaries. Wait for the completion event before releasing the model or buffers. An idle model keeps its pages and schedules no work.

## Adding an implementation

Keep the scalar kernel as the arithmetic reference. [AVX2](avx2.h) is selected once per layer when every selected CPU has verified support and every adjacent weight pair is safe for the full unsigned input range. Unsafe layers use exact scalar arithmetic. The model weights stay unchanged.

For a new CPU kernel, implement the [tile contract](tile.h), select it during [preparation](prepare.h) and compare against the C reference. Future hardware accelerators should use the existing driver and DMA engines. No GPU or NPU inference driver is included.

For hardware video input, the [decoder interface](../drivers/video/decoder.h) describes a surface, submits an access unit and signals completion. The [HD 530 driver](../drivers/gpu/intel/video.h) decodes H.264. The CPU reads its Y-tiled NV12 surface directly through the same [image tiles](image.h) used for linear input. A one-channel model skips chroma. Only diagnostic export converts the whole surface to linear NV12.

The [host tests](../tests/cpu/inference_test.c) compare dense results and [spatial outputs](../tests/cpu/spatial.h) with independent 64-bit calculations. The [QEMU test](../tests/vm/inference.h) runs dense and spatial chains on three guest workers. The [optional physical diagnostic](../core/ENGINE.md#optional-x64-int8-benchmark) times each prepared operator from submission through callback with automatic selection or scalar C. It checks every byte of the final output after timing.

## Open performance issue on the Dell

On the Core i5-6500T, median dense latency with `infer scalar` rose from 369.808 µs to 374.691 µs (+1.3%) after the model loading refactor. The AVX2 median stayed near 17.57 µs. Each median covers 2,020 timed submissions of a 120 × 256 by 256 × 96 product. Core 0 ran NativeOS while cores 1–3 computed.

In a separate run, core 2 finished last in the slowest sample of each of 20 rounds. The trace captures only those peak samples. The cause remains open. To isolate it, rotate the same tile ranges among cores 1–3 and record each worker’s elapsed ticks. Check whether the delay follows a core or a tile range.
