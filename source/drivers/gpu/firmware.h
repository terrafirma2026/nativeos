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
// A layout lookup key, independent of addresses, connector order and
// advertised resolutions. Only called after validation of every EDID block.
// EDID 1.x bytes 8..15 are PNP manufacturer, product and numeric serial.
static __attribute__((cold)) uint64_t gpu_sink_key(const uint8_t *e){
    unsigned vendor=(e[8]<<8)|e[9];
    if(vendor&0x8000)return 0;
    for(unsigned shift=0;shift<=10;shift+=5){
        unsigned letter=(vendor>>shift)&31;
        if(!letter||letter>26)return 0;
    }
    const uint8_t *model=NULL,*serial=NULL;
    unsigned model_len=0,serial_len=0;
    for(unsigned i=54;i+18<=126;i+=18){
        const uint8_t *d=e+i;
        if(d[0]||d[1]||d[2]||d[4]||(d[3]!=0xfc&&d[3]!=0xff))continue;
        const uint8_t *s=d+5;
        unsigned n=0,meaningful=0;
        while(n<13&&s[n]&&s[n]!=10){
            if(s[n]<32||s[n]>126)return 0;
            if(s[n]!=' '&&s[n]!='0')meaningful=1;
            n++;
        }
        while(n&&s[n-1]==' ')n--;
        if(d[3]==0xff){
            if(serial)return 0;
            serial=s;serial_len=meaningful?n:0;
        }else{
            if(model)return 0;
            model=s;model_len=n;
        }
    }
    unsigned number=e[12]|(e[13]<<8)|(e[14]<<16)|((unsigned)e[15]<<24);
    int numeric=number&&number!=UINT32_MAX&&number!=0x01010101;
    // FNV-1a over the identity fields only. A textual serial can
    // distinguish panels whose numeric serial is a shared default.
    uint64_t key=14695981039346656037ULL;
    const uint64_t prime=1099511628211ULL;
    for(unsigned i=8;i<(numeric?16u:12u);i++)key=(key^e[i])*prime;
    key=(key^(unsigned)(numeric+2*!!serial_len))*prime;
    for(unsigned i=0;i<serial_len;i++)key=(key^serial[i])*prime;
    if(!numeric&&!serial_len){
        // Serial-less displays get a model fingerprint. The production
        // date and physical dimensions are independent of the boot mode.
        if(!model_len&&!e[10]&&!e[11])return 0;
        for(unsigned i=0;i<model_len;i++)key=(key^model[i])*prime;
        for(unsigned i=0;i<2;i++)key=(key^e[16+i])*prime;
        for(unsigned i=0;i<2;i++)key=(key^e[21+i])*prime;
    }
    return key;
}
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
