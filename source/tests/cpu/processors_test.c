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
#include "filesystem/disk.h"
typedef struct {unsigned a,b,c,d;} CpuId;
static unsigned supported;
static CpuId cpu_leaf(unsigned leaf,unsigned sub){
    if(!leaf)return (CpuId){.a=supported};
    if(leaf==1)return (CpuId){.b=5u<<24};
    if(leaf==0x80000000)return (CpuId){.a=supported==0x80000026?supported:0};
    if(leaf!=supported||sub>2)return (CpuId){0};
    const CpuId levels[]={{1,2,1<<8,5},{3,8,2<<8,5},{4,16,5<<8,5}};
    return levels[sub];
}
#include "boot/x86/multiboot/processors.h"
#define ARM_CPUS 8
static unsigned board_mpidr(unsigned slot){return slot<<8;}
#include "boot/arm64/topology.h"
static void boot_paths(void){
    CpuTopology t;
    uint8_t m[44+8*5+16*2+2]={[4]=sizeof m,
        [44]=0,8,0,4,1,0,0,0, 0,8,0,5,1,0,0,0, 0,8,0,6,0,0,0,0,
        0,8,0,255,1,0,0,0, 0,8,0,12,1,0,0,0,
        [84]=9,16,0,0,20,0,0,0,1, [100]=9,16,0,0,1,1,0,0,1,
        [116]=0,0};
    unsigned leaf[]={0x1f,0xb,0x80000026,0};
    for(unsigned i=0;i<4;i++){
        supported=leaf[i];
        madt_processors(&t,m);
        assert(t.count==4&&t.location[0].hardware_id==5&&t.location[1].hardware_id==4);
        assert(t.location[2].hardware_id==12&&t.location[3].hardware_id==20);
        if(supported){
            assert(t.cores==3&&t.packages==2&&t.location[0].thread==1);
            assert(t.location[1].core==2&&t.location[2].core==6&&t.location[3].package==1);
        }else assert(t.cores==4&&t.packages==1);
    }
    madt_processors(&t,NULL);
    assert(t.count==1&&t.location[0].hardware_id==5);
    arm_topology(&t,(1u<<2)|(1u<<7));
    assert(t.count==3&&t.cores==3&&t.packages==1);
    assert(!arm_logical_id(&t,1)&&arm_logical_id(&t,2)==1&&arm_logical_id(&t,7)==2);
    assert(t.location[1].hardware_id==0x200&&t.location[2].hardware_id==0x700);
    assert(!topology_add(&t,t.location[1]));
    arm_topology(&t,0);
    assert(t.count==1&&!arm_logical_id(&t,2));
    puts("PASS sparse ARM slots, wide affinity, MADT filtering, CPUID domains and foreground fallback");
}
int main(void){
    boot_paths();
    EFI_MP_SERVICES_PROTOCOL mp={.GetNumberOfProcessors=counts,.WhoAmI=current,.GetProcessorInfo=read_cpu};
    CpuTopology t;
    processors_read(&t,NULL,9);
    assert(t.count==1&&t.location[0].hardware_id==9);
    boot=5;
    for(unsigned i=0;i<CPU_LIMIT+2;i++){
        info[i].StatusFlag=6+(i==boot);
        info[i].ProcessorId=i*2;
        info[i].Location=(EFI_CPU_PHYSICAL_LOCATION){i/32,i/2%16,i%2};
    }
    total=enabled=32;
    processors_read(&t,&mp,10);
    assert(t.count==32&&t.cores==16&&t.packages==1);
    assert(t.location[0].hardware_id==10&&t.location[0].thread==1&&t.location[5].hardware_id==0);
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
    assert(t.count==4&&t.location[1].hardware_id==0&&t.location[2].hardware_id==14&&t.location[3].hardware_id==16);
    processors_read(&t,&mp,8);
    assert(t.count==1&&t.location[0].hardware_id==8);
    puts("PASS firmware CPU topology, BSP ordering, SMT, sockets, disabled, unhealthy, duplicate and wide IDs");
}
