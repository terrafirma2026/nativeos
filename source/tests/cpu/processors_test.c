#include <assert.h>
#include <stdio.h>
#include <efi.h>
#include "boot/x86/efi/processors.h"

static EFI_PROCESSOR_INFORMATION info[CPU_LIMIT+2];
static UINTN total,enabled,boot;
static EFI_STATUS EFIAPI counts(EFI_MP_SERVICES_PROTOCOL *mp,UINTN *n,UINTN *on){
    (void)mp;*n=total;*on=enabled;return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI current(EFI_MP_SERVICES_PROTOCOL *mp,UINTN *index){
    (void)mp;*index=boot;return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI read_cpu(EFI_MP_SERVICES_PROTOCOL *mp,UINTN i,EFI_PROCESSOR_INFORMATION *out){
    (void)mp;assert(i<total);
    *out=info[i];return EFI_SUCCESS;
}
int main(void){
    EFI_MP_SERVICES_PROTOCOL mp={.GetNumberOfProcessors=counts,.WhoAmI=current,.GetProcessorInfo=read_cpu};
    CpuTopology t;
    processors_read(&t,NULL,9);
    assert(t.count==1&&t.location[0].apic==9);
    boot=5;
    for(unsigned i=0;i<CPU_LIMIT+2;i++){
        info[i].StatusFlag=6+(i==boot);
        info[i].ProcessorId=i*2;
        info[i].Location=(EFI_CPU_PHYSICAL_LOCATION){i/32,i/2%16,i%2};
    }
    total=enabled=32;
    processors_read(&t,&mp,10);
    assert(t.count==32&&t.cores==16&&t.packages==1);
    assert(t.location[0].apic==10&&t.location[0].thread==1&&t.location[5].apic==0);
    total=enabled=CPU_LIMIT+2;
    processors_read(&t,&mp,10);
    assert(t.count==CPU_LIMIT&&t.cores==32&&t.packages==2);
    total=9;enabled=8;
    info[1].StatusFlag=4; // disabled
    info[2].StatusFlag=2; // unhealthy
    info[3].ProcessorId=10;
    info[4].ProcessorId=255;
    info[6].ProcessorId=0x100000000ULL;
    processors_read(&t,&mp,10);
    assert(t.count==4&&t.location[1].apic==0&&t.location[2].apic==14&&t.location[3].apic==16);
    processors_read(&t,&mp,8);
    assert(t.count==1&&t.location[0].apic==8);
    puts("PASS firmware CPU topology, BSP ordering, SMT, sockets, disabled, unhealthy, duplicate and wide IDs");
}
