#pragma once
#include <stdint.h>
#include <stddef.h>

// Dense layers consume contiguous rows of U8 values. Weights are signed,
// output-major [outputs][inputs]. Bias is optional, in accumulator units.
// Adjacent layers share the same activation zero point at their boundary.
typedef struct {
    uint32_t inputs,outputs;
    const int8_t *weights;
    const int32_t *bias;
    uint8_t input_zero,output_zero,shift;
} NativeDense;

typedef struct NativeInference NativeInference;
enum { INFER_OK, INFER_BUSY, INFER_INVALID, INFER_CANCELLED };
typedef void (*NativeInferred)(void *context,int status);

// Foreground only. Bit k selects logical CPU k. Zero selects bounded
// foreground execution. Prepare copies weights and bias into owned pages.
// Pass scalar=1 for reference execution. NULL means invalid or unavailable.
NativeInference *native_infer_prepare(const NativeDense *layers,unsigned count,
                                      unsigned rows,uint64_t workers,int scalar);
// One submission in flight. Byte lengths must cover the contiguous tensors.
// On success, retain disjoint input and output until the callback. Submit
// never calls back inline. Failed submissions produce no completion.
int native_infer_submit(NativeInference *,const uint8_t *input,size_t input_bytes,
                        uint8_t *output,size_t output_bytes,NativeInferred,void *context);
void native_infer_cancel(NativeInference *);
int native_infer_release(NativeInference *); // INFER_BUSY until completion
