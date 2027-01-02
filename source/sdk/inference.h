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

// One contiguous H x W x C tensor. The zero point is inherited by the
// next layer. Pooling preserves it and excludes padding from the mean.
typedef struct {
    uint32_t width,height,channels;
    uint8_t zero;
} NativeShape;
enum { INFER_CONV=1, INFER_DEPTHWISE, INFER_MAX_POOL, INFER_AVG_POOL };
typedef struct {
    uint32_t op;
    uint16_t width,height,stride_x,stride_y;
    uint16_t left,top,right,bottom;
    // Conv weights [output][y][x][input]. Depthwise [channel][y][x].
    // Only conv sets outputs. Leave all filter fields zero for pooling.
    uint32_t outputs;
    const int8_t *weights;
    const int32_t *bias;
    uint8_t output_zero,shift;
} NativeLayer;

typedef struct {
    NativeShape input,output;
    unsigned layers;
} NativeModelInfo;

typedef struct NativeInference NativeInference;
enum { INFER_OK, INFER_BUSY, INFER_INVALID, INFER_CANCELLED };
typedef void (*NativeInferred)(void *context,int status);

// Foreground only. Bit k selects logical CPU k. Zero selects bounded
// foreground execution. Prepare copies weights and bias into owned pages.
// Pass scalar=1 for reference execution. NULL means invalid or unavailable.
NativeInference *native_infer_prepare(const NativeDense *layers,unsigned count,
                                      unsigned rows,uint64_t workers,int scalar);
// Writes the final shape on success. Uses the same submit/cancel/release API.
NativeInference *native_infer_prepare_2d(const NativeLayer *layers,unsigned count,
                                         NativeShape input,NativeShape *output,
                                         uint64_t workers,int scalar);
// NIM1 sequential models. Keep bytes stable until decode returns. Load uses
// the foreground filesystem task. The caller's limit bounds file size and
// prepared storage separately. On failure info is left unchanged.
NativeInference *native_infer_decode(const void *data,size_t bytes,NativeModelInfo *info,
                                     uint64_t workers,int scalar);
NativeInference *native_infer_load(const char *path,unsigned limit,NativeModelInfo *info,
                                   uint64_t workers,int scalar);
// Packed RGB/BGR or limited-range NV12 in one allocation, with byte pitches.
// Pixel coordinates are absolute. Chroma samples cover 2 x 2 source pixels.
// Output is interleaved RGB (3 channels) or luma (1). Apply a common Q8
// multiplier to each byte, round, add output.zero and clamp. Identity = 256.
enum { INFER_RGB=1, INFER_BGR, INFER_NV12_601, INFER_NV12_709, INFER_NV12_Y_709 };
typedef struct {
    uint16_t width,height,x,y,crop_width,crop_height;
    uint32_t pitch,uv_offset,uv_pitch;
    uint16_t format,gain_q8;
} NativeImage;
NativeInference *native_image_prepare(NativeImage image,NativeShape output,
                                      uint64_t workers,int scalar);
// Highest response of a score grid or a NIM1 box grid, in model input coordinates.
// Ties select the first row-major cell. The score scale belongs to the model.
typedef struct {uint32_t x,y,width,height;uint8_t score;} NativeBox;
int native_infer_peak(const NativeInference *,const NativeModelInfo *,
                      const uint8_t *scores,size_t bytes,NativeBox *);
// One submission in flight. Byte lengths must cover the contiguous tensors.
// On success, retain disjoint input and output until the callback. Submit
// never calls back inline. Failed submissions produce no completion.
int native_infer_submit(NativeInference *,const uint8_t *input,size_t input_bytes,
                        uint8_t *output,size_t output_bytes,NativeInferred,void *context);
void native_infer_cancel(NativeInference *);
int native_infer_release(NativeInference *); // INFER_BUSY until completion
