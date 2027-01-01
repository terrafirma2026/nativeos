// A returning firmware callback and private ACPI tables. The restart port
// is never used. The VM fixture covers the detached response deadline.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <efi.h>
#include <efilib.h>
#include "network/wire.h"
#include "filesystem/volume.h"
#include "core/engine.h"
#include "core/timers/tsc.h"
#include "core/timers/ordered.h"
#include "core/timers/timer.h"
#include "core/io.h"
static void timer_rearm(void){assert(0);}
static struct {unsigned stage;UINTN mmio;} nv;
static UINT32 reg_get(unsigned offset){(void)offset;assert(0);return 0;}
static void reg_set(unsigned offset,UINT32 value){(void)offset;(void)value;assert(0);}
static struct {int run;} desktop_job;
static int executing,enabled,inside;
static unsigned entries,returns,cancels;
static void ring_cancel(void){assert(!inside&&!cancels);cancels++;}
static const char *message;
static void note(const char *text){assert(!inside);message=text;}
static int firmware_enter(void){
    assert(!inside&&!executing&&!desktop_job.run&&!io_granted&&!pending_io);
    int prior=enabled;
    inside=1;
    return prior;
}
static void firmware_leave(int prior){
    assert(inside);
    enabled=prior;inside=0;returns++;
}
#include "platform/acpi.h"
#include "platform/reset.h"

static EFI_STATUS EFIAPI shutdown(EFI_RESET_TYPE kind,EFI_STATUS status,UINTN n,CHAR16 *data){
    assert(inside&&power_active==POWER_WAITING&&cancels==1);
    enabled=!enabled; // Simulate an unexpected firmware return with a changed IF.
    assert(kind==EfiResetShutdown&&status==EFI_SUCCESS&&!n&&!data);
    entries++;
    return EFI_DEVICE_ERROR;
}
EFI_RUNTIME_SERVICES *RT;
static void returned_shutdown(int prior){
    EFI_RUNTIME_SERVICES runtime={.ResetSystem=shutdown};
    RT=&runtime;enabled=prior;
    power_pending=power_active=entries=returns=cancels=0;
    message=NULL;
    assert(power_request(2)&&!power_request(2));
    power_active=POWER_POSTED;
    desktop_job.run=1;power_handoff();desktop_job.run=0;
    executing=1;power_handoff();executing=0;
    io_granted=&desktop_job;power_handoff();io_granted=NULL;
    IoRequest request={0};
    pending_io=&request;power_handoff();pending_io=NULL;
    assert(power_runnable()&&!entries&&!message&&!cancels);
    power_handoff();
    assert(entries==1&&returns==1&&!inside&&enabled==prior);
    assert(power_active==POWER_FAILED&&!power_runnable()&&power_pending==2);
    assert(message&&strstr(message,"failed")&&!timers.head);
    power_handoff();
    assert(entries==1&&cancels==1&&!power_request(2));
    RT=NULL;
}
static void checksum_table(UINT8 *bytes,unsigned n,unsigned slot){
    bytes[slot]=0;
    unsigned sum=0;
    for(unsigned i=0;i<n;i++)sum+=bytes[i];
    bytes[slot]=(UINT8)-sum;
}
static void reset_gate(void){
    UINT8 rsdp[36]="RSD PTR ",xsdt[44]="XSDT",fadt[129]="FACP";
    rsdp[15]=2;rsdp[20]=sizeof rsdp;xsdt[4]=sizeof xsdt;fadt[4]=sizeof fadt;
    UINT64 addr_x=(UINTN)xsdt,addr_f=(UINTN)fadt;
    memcpy(rsdp+24,&addr_x,8);memcpy(xsdt+36,&addr_f,8);
    checksum_table(rsdp,20,8);checksum_table(rsdp,36,32);checksum_table(xsdt,sizeof xsdt,9);
    EFI_CONFIGURATION_TABLE table={.VendorGuid=ACPI_20_TABLE_GUID,.VendorTable=rsdp};
    EFI_SYSTEM_TABLE sys={.NumberOfTableEntries=1,.ConfigurationTable=&table};
    fadt[113]=4;fadt[116]=1;fadt[117]=8;fadt[119]=1;fadt[120]=0xb2;fadt[128]=0x73;
    const unsigned offsets[]={113,116,117,118,127};
    for(unsigned i=0;i<sizeof offsets/sizeof offsets[0];i++){
        fadt[offsets[i]]^=i?1:4;
        checksum_table(fadt,sizeof fadt,9);
        acpi_scan(&sys);acpi_power_prepare();
        assert(boot_fadt==fadt&&!lab_can_reboot());
        fadt[offsets[i]]^=i?1:4;
    }
    acpi_scan(&sys);acpi_power_prepare();
    assert(!lab_can_reboot()); // stale checksum
    checksum_table(fadt,sizeof fadt,9);
    acpi_scan(&sys);acpi_power_prepare();
    assert(lab_can_reboot()&&restart_port==0xb2&&restart_byte==0x73);
    // An IOMMU record must be discovered even on a board without a reset port.
    UINT8 table1[48]="DMAR",table2[48]="IVRS",both[52]="XSDT";
    table1[4]=table2[4]=48;both[4]=sizeof both;
    UINT64 root=(UINTN)both,unit=(UINTN)table1;
    memcpy(rsdp+24,&root,8);checksum_table(rsdp,36,32);
    memcpy(both+36,&unit,8);checksum_table(both,sizeof both,9);
    acpi_scan(&sys);acpi_power_prepare();
    assert(boot_acpi==1&&!boot_fadt&&!restart_port&&boot_iommu==table1);
    unit=(UINTN)table2;memcpy(both+44,&unit,8);checksum_table(both,sizeof both,9);
    acpi_scan(&sys);assert(boot_acpi<0);
    both[9]++;acpi_scan(&sys);assert(!boot_acpi&&!boot_iommu);
}
int main(void){
    hz=1000000;
    assert(!power_request(1)&&!power_request(2));
    returned_shutdown(0);returned_shutdown(1);
    puts("PASS foreground-only shutdown, single firmware call, interrupt state and terminal failure");
    reset_gate();
    puts("PASS FADT checksum and reset support flag, I/O register width and range");
}
