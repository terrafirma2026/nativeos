# NativeOS inference

NativeOS applications linked into the system can use the [public C API](../sdk/inference.h). The engine uses NativeOS pages, worker mailboxes and foreground events. It has no scheduler, device registry or background job of its own. Dynamically loaded programs do not yet have an inference binding.

## First operator

A model is an array of dense layers. Each layer maps a row of unsigned bytes to another row of unsigned bytes. Store signed weights in output-major order. The optional signed 32-bit bias is in accumulator units.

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

## Execution and ownership

- Prepare once from the foreground. Preparation is synchronous and scales with weight count. It validates shapes and INT32 bounds, folds input offsets into the bias and packs weights. The caller may then discard the source arrays.
- The worker mask uses logical CPU numbers. Zero runs bounded foreground tiles on all architectures. On x86-64, bits 1 through 63 select online workers. For example, `0x0e` selects cores 1–3. Core 0 retains foreground work. The engine never silently reassigns a requested core.
- Submit one request at a time across the engine. Keep input, output and callback context alive until completion. Input and output must be disjoint. A rejected submission produces no callback. A worker becoming busy between layers reports `INFER_BUSY` through the callback. Only consume output on `INFER_OK`.
- A standard tile spans one row, 16 output columns and up to 1,024 inputs. With up to 256 aligned inputs and full output blocks, AVX2 can share weights across four rows or, on multiple workers, five. The five-row tile covers at most 20,480 multiply-accumulates. Each worker owns a contiguous range of tiles. Where the rows divide evenly, it reuses a packed weight block across up to eight tiles before advancing to the next columns.
- Foreground execution advances one tile per turn. A worker can group up to eight tiles when idle, checking for cancellation, device work and speed requests between tiles. An outstanding local timer or a serviced device queue limits the turn to one tile. Workers signal completion through their existing reply interrupt. The foreground dispatches the next layer or application callback.
- Reuse a prepared model by submitting again from the callback. Cancellation takes effect at tile boundaries. Wait for the completion event before releasing the model or buffers. An idle model keeps its pages and schedules no work.

## Adding an implementation

Keep the scalar kernel as the arithmetic reference. [AVX2](avx2.h) is selected once per layer when every selected CPU has verified support and every adjacent weight pair is safe for the full unsigned input range. Unsafe layers use exact scalar arithmetic. The model weights stay unchanged.

For a new CPU kernel, implement the [tile contract](tile.h), select it during [preparation](engine.h) and compare against the C reference. Future hardware accelerators should use the existing driver and DMA engines. No GPU or NPU inference driver is included.

The [host tests](../tests/cpu/inference_test.c) cover numerical parity and lifecycle. The [QEMU test](../tests/vm/inference.h) runs two layers on three guest workers, cancels and resubmits. For physical tests, the [optional diagnostic](../core/ENGINE.md#optional-x64-int8-benchmark) measures submission through callback on the same model with automatic selection or scalar C.
