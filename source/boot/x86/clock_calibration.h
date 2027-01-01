// Shared TSC reference measurements. Only the EFI development profile has boot services.
#include "core/timers/units.h"
typedef struct {UINT64 frequency,last;} BootCounter;
// UEFI EFI_TIMESTAMP_PROTOCOL. Both callbacks take no protocol instance.
typedef struct {
    UINT64 (EFIAPI *read)(void);
    EFI_STATUS (EFIAPI *properties)(BootCounter *);
} BootTimestamp;
typedef struct {UINT64 count,mid,width;} BootSample;
typedef struct {
    BootCounter ref;
    BootTimestamp *stamp;
    EFI_EVENT guard;
    BootSample start;
    UINT16 port;
} BootClock;

// ACPI 6.5 sections 4.8.3.3 and 5.2.9. ACPI discovery verified the checksum.
// Accept only a complete 32-bit system I/O register. No speculative MMIO.
static UINT16 boot_pm_port(const UINT8 *f,BootCounter *out){
    if(!f||u32le(f+4)<116||f[91]!=4)return 0;
    UINT32 flags=u32le(f+112);
    if(flags&(1u<<20))return 0; // hardware-reduced ACPI
    UINT64 port=u32le(f+76);
    if(u32le(f+4)>=220&&u64le(f+212)){
        if(f[208]!=1||f[210]||(f[211]&&f[211]!=3)||
           (f[209]!=32&&(f[209]!=24||(flags&256))))return 0;
        port=u64le(f+212);
    }
    if(!port||port>0xfffc||(port&3))return 0;
    *out=(BootCounter){3579545,(flags&256)?UINT32_MAX:0xffffff};
    return (UINT16)port;
}
static BootSample boot_sample(const BootClock *c){
    UINT64 first=ordered_time(),count;
    if(c->port){
        UINT32 pm;
        __asm__ volatile("inl %w1,%0":"=a"(pm):"d"(c->port):"memory");
        count=pm&c->ref.last;
    }else count=c->stamp->read();
    UINT64 width=ordered_time()-first;
    return (BootSample){count,first+width/2,width};
}
// A VM exit can dominate a single PM read. Keep the shortest bracket.
static BootSample boot_reference(const BootClock *c){
    BootSample best=boot_sample(c);
    if(c->port)for(unsigned i=1;i<8;i++){
        BootSample s=boot_sample(c);
        if(s.width<best.width)best=s;
    }
    return best;
}
static UINT64 boot_rate(BootCounter ref,BootSample a,BootSample b){
    if(a.count>ref.last||b.count>ref.last)return 0;
    UINT64 n=b.count-a.count;
    if(b.count<a.count)n+=ref.last+1;
    UINT64 dt=b.mid-a.mid;
    // Require enough counter resolution and reject interrupted reads.
    if(!dt||n<2048||n>3*ref.frequency||a.width>dt/512||b.width>dt/512)return 0;
    __uint128_t rate=((__uint128_t)dt*ref.frequency+n/2)/n;
    return rate>=1000000&&rate<=TSC_MAX_HZ?(UINT64)rate:0;
}
// PM timer reads can stall under emulation. Replace a slow or expired
// baseline so one interrupted read cannot poison the whole calibration.
static inline UINT64 boot_pm_rate(BootCounter ref,BootSample *start,BootSample end){
    UINT64 rate=boot_rate(ref,*start,end);
    if(!rate&&(end.width<start->width||((end.count-start->count)&ref.last)>3*ref.frequency))
        *start=end;
    return rate;
}
#ifndef NATIVE_MULTIBOOT
static void boot_clock_begin(BootClock *c){
    CpuId vendor=cpu_leaf(0,0);
    if(vendor.a>=0x15){
        CpuId ratio=cpu_leaf(0x15,0);
        hz=tsc_rate(ratio.a,ratio.b,ratio.c);
        if(hz)return;
        // On Intel parts with a ratio but no crystal frequency, retain
        // the nominal base rate only if no reference measurement succeeds.
        if(ratio.a&&ratio.b&&!ratio.c&&vendor.a>=0x16&&
           vendor.b==0x756e6547&&vendor.d==0x49656e69&&vendor.c==0x6c65746e&&
           cpu_leaf(0x80000000,0).a>=0x80000007&&(cpu_leaf(0x80000007,0).d&256))
            hz=tsc_rate(1,cpu_leaf(0x16,0).a&65535,1000000);
    }
    c->port=boot_pm_port(boot_fadt,&c->ref);
    if(!c->port){
        EFI_GUID id={0xafbfde41,0x2e6e,0x4262,{0xba,0x65,0x62,0xb9,0x23,0x6e,0x54,0x95}};
        if(EFI_ERROR(BS->LocateProtocol(&id,NULL,(void**)&c->stamp))||
           !c->stamp||!c->stamp->read||!c->stamp->properties||
           EFI_ERROR(c->stamp->properties(&c->ref))||c->ref.frequency<1000000||
           c->ref.frequency>TSC_MAX_HZ||c->ref.last<4*c->ref.frequency)return;
    }
    EFI_EVENT guard=NULL;
    if(EFI_ERROR(BS->CreateEvent(EVT_TIMER,TPL_APPLICATION,NULL,NULL,&guard)))return;
    if(EFI_ERROR(BS->SetTimer(guard,TimerRelative,20000000))){
        BS->CloseEvent(guard);return;
    }
    c->guard=guard;
    c->start=boot_reference(c);
}
static void boot_clock_mark(BootClock *c,int final){
    if(!c->guard)return;
    BootSample end=boot_reference(c);
    int valid=BS->CheckEvent(c->guard)==EFI_NOT_READY;
    UINT64 rate=valid?boot_rate(c->ref,c->start,end):0;
    if(rate)hz=rate;
    // A slow wallpaper read may span multiple wraps of a 24-bit PM clock.
    // Start a fresh window over key loading, storage setup and PCI discovery.
    if(!final){
        if(valid)return;
        if(!EFI_ERROR(BS->SetTimer(c->guard,TimerRelative,20000000))){
            c->start=boot_reference(c);return;
        }
    }
    BS->CloseEvent(c->guard);
    c->guard=NULL;
}
#endif
