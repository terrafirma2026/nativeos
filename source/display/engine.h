// One decision per frame. A backend consumes retained commands before
// rasterisation and leaves only the regions needing CPU work in damage[].
#pragma once
enum { GPU_FAULT=-2, GPU_DECLINED=-1 };
enum { GPU_FILL=1, GPU_FLIP=2, GPU_DMA=4 };
typedef struct {
    const char *name;
    unsigned features;
    int (*begin)(void);
    int (*switching)(void);
    void (*present)(void);
    void (*shutdown)(void);
    // Return remaining region count, GPU_DECLINED with damage intact,
    // or GPU_FAULT if writes to the target are no longer safe.
    // damage points to the full MAX_LAYERS*2 output array, count is its input length.
    // A driver may park its owner. Retire any device work before returning.
    int (*render)(const Display *,const SceneList *,const uint32_t *base,
                  Damage *damage,unsigned count);
} GpuBackend;
static GpuBackend graphics;
static inline void gpu_bind(GpuBackend driver){graphics=driver;}
static inline int graphics_begin(void){return !graphics.begin||graphics.begin();}
static inline int graphics_switching(void){return graphics.switching&&graphics.switching();}
static inline void graphics_present(void){if(graphics.present)graphics.present();}
static inline void graphics_shutdown(void){
    if(graphics.shutdown)graphics.shutdown();
    graphics=(GpuBackend){0};
}
