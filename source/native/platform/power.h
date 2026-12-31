// Multiboot has no EFI runtime table. Use the ACPI fixed hardware interface
// only when firmware supplies a static S5 package and system I/O registers.
static UINT16 pm_control[2],pm_sleep[2],restart_port;
static UINT8 restart_byte;

static int s5_integer(const UINT8 **at,const UINT8 *end,UINT16 *bits){
    if(*at>=end)return 0;
    unsigned op=*(*at)++;
    if(op==0x0a&&*at<end)op=*(*at)++;
    else if(op>1)return 0;
    if(op>7)return 0;
    *bits=op<<10;
    return 1;
}
static int s5_package(const UINT8 *p,const UINT8 *end){
    // Name (_S5_, Package (...) { SLP_TYPa, SLP_TYPb, ... })
    unsigned len=*p,extra=len>>6;
    if(end-p<2+extra)return 0;
    if(extra){
        len&=15;
        for(unsigned i=0;i<extra;i++)len|=(unsigned)p[1+i]<<(4+i*8);
    }
    if(len<4+extra||len>(unsigned)(end-p))return 0;
    end=p+len;
    p+=1+extra;
    return *p++>=2&&s5_integer(&p,end,pm_sleep)&&s5_integer(&p,end,pm_sleep+1);
}
static void acpi_power_prepare(void){
    restart_port=pm_control[0]=pm_control[1]=0;
    const UINT8 *f=boot_fadt;
    if(boot_acpi!=1||!f)return;
    unsigned len=u32le(f+4),flags=u32le(f+112);
    if(len>=129&&(flags&(1u<<10))&&f[116]==1&&f[117]==8&&!f[118]&&
       f[119]<=1&&u64le(f+120)>0&&u64le(f+120)<=65535){
        restart_port=u64le(f+120);
        restart_byte=f[128];
    }
    if((flags&(1u<<20))||f[89]!=2)return;
    UINT32 a=u32le(f+64),b=u32le(f+68);
    if(!a||a>65534||b>65534)return;
    UINT64 addr=len>=148?u64le(f+140):0;
    if(!addr)addr=u32le(f+40);
    if(addr<4096||addr>0xfff00000u)return;
    const UINT8 *d=(const UINT8 *)(UINTN)addr;
    unsigned n=u32le(d+4);
    if(n<46||!same_bytes(d,(const UINT8*)"DSDT",4)||!acpi_valid(d,n))return;
    unsigned matches=0;
    for(unsigned i=37;i+9<=n;i++){
        if(d[i]!='_'||!same_bytes(d+i,(const UINT8*)"_S5_",4)||d[i+4]!=0x12)continue;
        if(d[i-1]!=8&&!(i>=38&&d[i-2]==8&&d[i-1]==0x5c))continue;
        if(++matches>1||!s5_package(d+i+5,d+n))return;
    }
    if(matches){pm_control[0]=a;pm_control[1]=b;}
}
#ifndef NATIVE_VM_TEST
static void acpi_power_off(void){
    for(unsigned i=0;i<2&&pm_control[i];i++){
        UINT16 v;
        __asm__ volatile("inw %w1,%0":"=a"(v):"d"(pm_control[i]));
        v=(v&~0x3c00u)|pm_sleep[i]|0x2000;
        __asm__ volatile("outw %0,%w1"::"a"(v),"d"(pm_control[i]):"memory");
    }
}
static void acpi_restart(void){
    __asm__ volatile("outb %0,%w1"::"a"(restart_byte),"d"(restart_port):"memory");
}
#endif
