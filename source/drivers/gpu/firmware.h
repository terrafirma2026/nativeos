// Snapshot only active linear modes. Never keep firmware handles, EDID
// pointers or GOP callbacks after the boot services handoff.
#include "timing.h"
typedef struct {Display mode;uint64_t bytes;char name[32];unsigned hz;} GpuSurface;
static GpuSurface gpu_fb[DISPLAY_MAX];
static GpuTimings gpu_timings[DISPLAY_MAX];
static uint64_t gpu_sink_id[DISPLAY_MAX];
static unsigned gpu_count;

#ifndef NATIVE_MULTIBOOT
#include "edid.h"
static void gpu_forget_sink(unsigned index){
    gpu_fb[index].name[0]=0;gpu_fb[index].hz=0;
    gpu_timings[index].count=0;gpu_sink_id[index]=0;
}

static __attribute__((cold)) void gpu_firmware(void){
    gpu_count=0;
    for(unsigned j=0;j<DISPLAY_MAX;j++)gpu_forget_sink(j);
    if(!screen_aperture_size)return;
    gpu_fb[gpu_count++]=(GpuSurface){.mode=screen,.bytes=screen_aperture_size};
    EFI_GUID edid=EFI_EDID_ACTIVE_PROTOCOL_GUID;
    EFI_HANDLE *all=NULL;UINTN n=0;
    if(EFI_ERROR(BS->LocateHandleBuffer(ByProtocol,&GraphicsOutputProtocol,NULL,&n,&all))||!all)return;
    unsigned identified=0;
    for(UINTN i=0;i<n;i++){
        EFI_GRAPHICS_OUTPUT_PROTOCOL *g=NULL;
        GpuSurface candidate={0};
        if(EFI_ERROR(BS->HandleProtocol(all[i],&GraphicsOutputProtocol,(VOID **)&g))||
           !gop_surface(g,&candidate.mode))continue;
        uint64_t a=(uintptr_t)candidate.mode.pixels;
        candidate.bytes=g->Mode->FrameBufferSize;
        unsigned index=0;
        for(;index<gpu_count;index++){
            uint64_t b=(uintptr_t)gpu_fb[index].mode.pixels;
            if(a<b+gpu_fb[index].bytes&&b<a+candidate.bytes)break;
        }
        if(index==gpu_count){
            if(gpu_count==DISPLAY_MAX)continue;
            gpu_fb[gpu_count++]=candidate;
        }
        EFI_EDID_ACTIVE_PROTOCOL *active=NULL;
        if(EFI_ERROR(BS->HandleProtocol(all[i],&edid,(VOID **)&active)))continue;
        if(!active||!active->Edid||!active->SizeOfEdid)continue;
        // An exact alias (often ConsoleOut) may supply the physical
        // monitor's EDID. A partial overlap cannot identify its owner.
        GpuSurface *s=gpu_fb+index;
        // Even a second malformed descriptor means this might be a clone.
        // Do not apply a single sink's timing to multiple physical outputs.
        if((identified&(1u<<index))||s->mode.pixels!=candidate.mode.pixels||
           s->bytes!=candidate.bytes||s->mode.width!=candidate.mode.width||
           s->mode.height!=candidate.mode.height||s->mode.pitch!=candidate.mode.pitch||
           s->mode.red_first!=candidate.mode.red_first){
            for(unsigned j=index;j<gpu_count;j++){
                uint64_t b=(uintptr_t)gpu_fb[j].mode.pixels;
                if(a>=b+gpu_fb[j].bytes||b>=a+candidate.bytes)continue;
                identified|=1u<<j;
                gpu_forget_sink(j);
            }
            continue;
        }
        identified|=1u<<index;
        if(edid_parse(gpu_timings+index,active->Edid,active->SizeOfEdid,
                      s->mode.width,s->mode.height,s->name,&s->hz))
            gpu_sink_id[index]=gpu_sink_key(active->Edid);
    }
    FreePool(all);
    // Independent outputs can advertise identical EDIDs. Keep their
    // timings but never use that shared identity for a saved layout.
    unsigned ambiguous=0;
    for(unsigned i=0;i<gpu_count;i++)if(gpu_sink_id[i])
        for(unsigned j=0;j<i;j++)if(gpu_sink_id[i]==gpu_sink_id[j])
            ambiguous|=(1u<<i)|(1u<<j);
    for(unsigned i=0;i<gpu_count;i++)if(ambiguous&(1u<<i))gpu_sink_id[i]=0;
}
#endif
