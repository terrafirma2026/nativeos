// Scripted CPU, firmware timestamp and timer guard. Never issue a port read.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <efi.h>
#include <efilib.h>
#include "filesystem/volume.h"
typedef struct {UINT32 a,b,c,d;} CpuId;
static UINT64 hz,tsc,count;
static CpuId ratio;
static const UINT8 *boot_fadt;
static UINT64 ordered_time(void){return tsc;}
static CpuId cpu_leaf(UINT32 leaf,UINT32 sub){
    assert(!sub);
    switch(leaf){
    case 0:return (CpuId){0x16,0x756e6547,0x6c65746e,0x49656e69};
    case 0x15:return ratio;
    case 0x16:return (CpuId){.a=2800};
    case 0x80000000:return (CpuId){.a=0x80000007};
    case 0x80000007:return (CpuId){.d=256};
    default:assert(0);
    }
}
#include "boot/x86/clock_calibration.h"

static void ports(void){
    UINT8 f[220]={0};
    BootCounter ref={0};
    assert(!boot_pm_port(NULL,&ref)&&!boot_pm_port(f,&ref));
    f[4]=116;f[91]=4;f[76]=8;f[77]=6;
    assert(boot_pm_port(f,&ref)==0x608&&ref.frequency==3579545&&ref.last==0xffffff);
    f[113]=1;f[4]=220;f[208]=1;f[209]=32;f[211]=3;f[212]=8;f[213]=0x18;
    assert(boot_pm_port(f,&ref)==0x1808&&ref.last==UINT32_MAX);
    // A malformed nonzero extended descriptor must not authorize the
    // conflicting legacy port, even if its low 16 bits look usable.
    const UINT8 invalid[][2]={{91,3},{114,16},{208,0},{209,24},{210,1},{211,2},{212,9},{219,1}};
    for(unsigned i=0;i<sizeof invalid/sizeof *invalid;i++){
        unsigned pos=invalid[i][0];
        UINT8 saved=f[pos];f[pos]=invalid[i][1];
        assert(!boot_pm_port(f,&ref));
        f[pos]=saved;
    }
    f[113]=0;f[209]=24;f[211]=0;
    assert(boot_pm_port(f,&ref)==0x1808&&ref.last==0xffffff);
    puts("PASS PM timer descriptor widths, extended port priority and unsafe-address rejection");
}
static void rates(void){
    BootCounter pm={3579545,0xffffff};
    BootSample a={pm.last-1000,UINT64_MAX-999,200},b={3579545-1001,2700000000-1000,200};
    assert(boot_rate(pm,a,b)==2700000000);
    BootSample slow=a;
    slow.width=10000000;
    assert(!boot_pm_rate(pm,&slow,b)&&slow.mid==b.mid);
    BootSample next={b.count+pm.frequency,b.mid+2700000000,200};
    assert(boot_pm_rate(pm,&slow,next)==2700000000);
    slow=a;
    next=(BootSample){4*pm.frequency-1001,10800000000ULL-1000,250};
    assert(!boot_pm_rate(pm,&slow,next)&&slow.mid==next.mid);
    pm.last=UINT32_MAX;a.count=pm.last-1000;
    assert(boot_rate(pm,a,b)==2700000000);
    pm.last=UINT64_MAX;a.count=pm.last-1000;
    assert(boot_rate(pm,a,b)==2700000000);
    assert(!boot_rate(pm,a,a));
    b.width=10000000;assert(!boot_rate(pm,a,b));
    b.width=0;b.mid=UINT64_MAX/2;assert(!boot_rate(pm,a,b));
    b.mid=100000;b.count=2;assert(!boot_rate(pm,a,b));
    puts("PASS TSC and reference wraps, slow reads, short and implausible samples");
}
static unsigned armed,closed,expired,fail,located;
static UINT64 EFIAPI stamp(void){tsc+=30;return count;}
static EFI_STATUS EFIAPI properties(BootCounter *p){
    *p=(BootCounter){10000000,UINT64_MAX};return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI locate(EFI_GUID *id,void *reg,void **dst){
    static BootTimestamp timer={stamp,properties};
    assert(id->Data1==0xafbfde41&&!reg);
    *dst=&timer;located++;return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI create(UINT32 type,EFI_TPL tpl,EFI_EVENT_NOTIFY fn,void *ctx,EFI_EVENT *ev){
    assert(type==EVT_TIMER&&tpl==TPL_APPLICATION&&!fn&&!ctx);
    *ev=&armed;return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI arm(EFI_EVENT ev,EFI_TIMER_DELAY mode,UINT64 due){
    assert(ev==&armed&&mode==TimerRelative&&due==20000000);
    armed++;expired=0;return fail?EFI_DEVICE_ERROR:EFI_SUCCESS;
}
static EFI_STATUS EFIAPI check(EFI_EVENT ev){
    assert(ev==&armed);return expired?EFI_SUCCESS:EFI_NOT_READY;
}
static EFI_STATUS EFIAPI close_event(EFI_EVENT ev){
    assert(ev==&armed);closed++;return EFI_SUCCESS;
}
// Stall and WaitForEvent deliberately have no implementation.
static EFI_BOOT_SERVICES services={.LocateProtocol=locate,.CreateEvent=create,
    .SetTimer=arm,.CheckEvent=check,.CloseEvent=close_event};
EFI_BOOT_SERVICES *BS=&services;
int main(void){
    ports();rates();
    BootClock c={0};
    ratio=(CpuId){2,225,24000000,0};
    boot_clock_begin(&c);boot_clock_mark(&c,1);
    assert(hz==2700000000&&!located&&!armed&&!closed);
    hz=0;ratio.c=0;
    boot_clock_begin(&c);
    assert(hz==2800000000&&located==1&&armed==1);
    expired=1;tsc+=18000000000ULL;count+=60000000;
    boot_clock_mark(&c,0);
    assert(armed==2&&!closed&&hz==2800000000);
    tsc+=33000000-30;count+=110000;
    boot_clock_mark(&c,1);
    assert(hz==3000000000&&closed==1&&!c.guard);
    c=(BootClock){0};hz=0;ratio=(CpuId){0};fail=1;
    boot_clock_begin(&c);boot_clock_mark(&c,1);
    assert(closed==2&&!hz&&!c.guard);
    fail=0;c=(BootClock){0};
    boot_clock_begin(&c);
    tsc+=45000000-30;count+=150000;
    boot_clock_mark(&c,0);
    assert(hz==3000000000&&c.guard);
    // A later guard expiry preserves the first trustworthy measurement.
    expired=1;tsc+=12000000000ULL;count+=50000000;
    boot_clock_mark(&c,1);
    assert(closed==3&&!c.guard&&hz==3000000000);
    puts("PASS CPUID priority, measured timestamp over nominal, expired window restart and guard cleanup");
}
