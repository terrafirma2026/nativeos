#include "platform/acpi.h"
static void pin_inventory(EFI_SYSTEM_TABLE *sys){
    EFI_GUID guid=MPS_TABLE_GUID;
    for(UINTN i=0;i<sys->NumberOfTableEntries;i++){
        EFI_CONFIGURATION_TABLE *t=sys->ConfigurationTable+i;
        if(!eq((const UINT8 *)&t->VendorGuid,(const UINT8 *)&guid,16))continue;
        const UINT8 *p=t->VendorTable;
        if(!p||!eq(p,(const UINT8 *)"_MP_",4)||p[8]!=1||p[11]||!u32le(p+4))return;
        UINT8 sum=0;
        for(unsigned k=0;k<16;k++)sum+=p[k];
        if(sum)return;
        p=(const UINT8 *)(UINTN)u32le(p+4);
        unsigned n=u16le(p+4);
        if(eq(p,(const UINT8 *)"PCMP",4)&&n>=44&&(p[6]==1||p[6]==4)&&acpi_valid(p,n)){
            void *copy=NULL;
            if(!EFI_ERROR(BS->AllocatePool(EfiLoaderData,n,&copy))){
                cp(copy,p,n);
                mp_table=copy;
            }
        }
        return;
    }
}
static void smbios_name(const UINT8 *p,const UINT8 *end,unsigned idx,char *out,unsigned cap){
    if(!idx)return;
    while(p<end&&--idx){
        while(p<end&&*p)p++;
        if(p<end)p++;
    }
    while(p<end&&*p&&cap>1){*out++=(*p>=32&&*p<127)?*p:'?';p++;cap--;}
    *out=0;
}
static void platform_prepare(EFI_SYSTEM_TABLE *sys){
    acpi_scan(sys);
    pin_inventory(sys);
    acpi_power_prepare();
    if(cpu_leaf(0x80000000,0).a>=0x80000004)cpu_brand((uint8_t*)hardware.processor);
    EFI_GUID ids[]={SMBIOS3_TABLE_GUID,SMBIOS_TABLE_GUID};
    for(unsigned j=0;j<2;j++)for(UINTN i=0;i<sys->NumberOfTableEntries;i++){
        EFI_CONFIGURATION_TABLE *t=sys->ConfigurationTable+i;
        if(!eq((UINT8 *)&t->VendorGuid,(UINT8 *)&ids[j],16))continue;
        const UINT8 *e=t->VendorTable;
        if(!e)continue;
        if(!j&&(!eq(e,(const UINT8*)"_SM3_",5)||e[6]!=24||!acpi_valid(e,24)))continue;
        if(j&&(!eq(e,(const UINT8*)"_SM_",4)||e[5]!=31||!acpi_valid(e,31)))continue;
        UINTN addr=j?u32le(e+24):u64le(e+16),n=j?u16le(e+22):u32le(e+12);
        if(!addr||!n||n>0x100000||addr>0x7fffffffffffULL-n)continue;
        const UINT8 *p=(void *)addr,*end=p+n;
        while(end-p>=6&&p[0]!=127&&p[1]>=4&&p[1]<=end-p-2){
            const UINT8 *a=p+p[1],*z=a;
            while(end-z>=2&&(z[0]||z[1]))z++;
            if(end-z<2)break;
            if(p[0]==1&&p[1]>=6){
                smbios_name(a,z,p[4],manufacturer,sizeof manufacturer);
                smbios_name(a,z,p[5],model_name,sizeof model_name);
            }
            if(p[0]==17){
                MemoryModule *m=memory_record(p,p[1]);
                if(m&&p[1]>=17)smbios_name(a,z,p[16],m->slot,sizeof m->slot);
            }
            if(p[0]==27&&p[1]>=14){
                cooling_count++;
                if((p[6]&31)==3&&u16le(p+12)!=0x8000)fan_nominal=u16le(p+12);
            }
            if(p[0]==28)probe_count++;
            p=z+2;
        }
        return;
    }
}
