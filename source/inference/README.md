# NativeOS inference

NativeOS applications linked into the system can use the [public C API](../sdk/inference.h). The engine uses NativeOS pages, worker mailboxes and foreground events. It has no scheduler, device registry or background job of its own. Dynamically loaded programs do not yet have an inference binding.

## Quantised arithmetic

Dense and convolution layers map unsigned bytes to unsigned bytes. Store signed weights in output-major order. The optional signed 32-bit bias is in accumulator units.

```text
acc[j] = bias[j] + sum((input[k] - input_zero) * weights[j][k])
out[j] = clamp(round(acc[j] / 2^shift) + output_zero, 0, 255)
```

Rounding breaks ties toward positive infinity. A zero output offset implements a rectified output. Adjacent widths and zero points must agree. The format is an in-memory C description. Applications own file parsing, data conversion and interpretation of results.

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

For a new CPU kernel, implement the [tile contract](tile.h), select it during [preparation](engine.h) and compare against the C reference. Future hardware accelerators should use the existing driver and DMA engines. No GPU or NPU inference driver is included.

The [host tests](../tests/cpu/inference_test.c) compare dense results and [spatial outputs](../tests/cpu/spatial.h) with independent 64-bit calculations. The [QEMU test](../tests/vm/inference.h) runs dense and spatial chains on three guest workers. The [optional physical diagnostic](../core/ENGINE.md#optional-x64-int8-benchmark) times each prepared operator from submission through callback with automatic selection or scalar C. It checks every byte of the final output after timing.
