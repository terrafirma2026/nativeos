// Standard UEFI boot variables in the EFI_GLOBAL_VARIABLE namespace.
static EFI_GUID boot_global=EFI_GLOBAL_VARIABLE;
static void boot_name(unsigned kind,unsigned id,CHAR16 name[16]){
    const CHAR16 *s=kind==0?L"BootOrder":kind==1?L"BootNext":kind==2?L"BootCurrent":L"Boot0000";
    unsigned i=0;do{name[i]=s[i];}while(s[i++]);
    if(kind==3){
        const char *hex="0123456789ABCDEF";
        for(i=0;i<4;i++)name[4+i]=hex[(id>>(12-4*i))&15];
    }
}
// The single core 0 command owner yields after each indivisible call.
// No variable pointer or service invocation survives the checkpoint.
static void boot_variable_leave(int irq){
    firmware_leave(irq);
    if(io_checkpoint)io_checkpoint(&boot_global);
}
// Return byte count, -1 missing, -2 error or oversized.
int lab_boot_read(unsigned kind,unsigned id,UINT8 *buf,unsigned cap,UINT32 *attr){
    if(kind>3||id>65535||cap>4096||!RT||!RT->GetVariable)return -2;
    CHAR16 name[16];boot_name(kind,id,name);
    UINTN size=cap;
    int irq=firmware_enter();
    EFI_STATUS s=RT->GetVariable(name,&boot_global,attr,&size,buf);
    boot_variable_leave(irq);
    if(s==EFI_NOT_FOUND)return -1;
    return EFI_ERROR(s)||size>cap?-2:(int)size;
}
int lab_boot_write(unsigned kind,const UINT8 *buf,unsigned size){
    if(kind>1||(kind==0&&(!size||size>128||(size&1)))||
       (kind==1&&size!=0&&size!=2))return 1;
    if(!RT||!RT->GetVariable)return 3;
    UINT8 entry[4096];UINT32 attr=0;
    for(unsigned i=0;i<size;i+=2){
        unsigned id=buf[i]|((unsigned)buf[i+1]<<8);
        int n=lab_boot_read(3,id,entry,sizeof(entry),&attr);
        if(n<6||!(u32le(entry)&1))return 2;
        if(kind==0)for(unsigned j=0;j<i;j+=2)if(buf[j]==buf[i]&&buf[j+1]==buf[i+1])return 2;
    }
    CHAR16 name[16];boot_name(kind,0,name);
    UINT8 old[128];UINT32 oldattr=0;
    int existing=lab_boot_read(kind,0,old,sizeof(old),&oldattr);
    if(existing< -1)return 3;
    if(!size&&existing==-1)return 0;
    if(size&&existing==(int)size&&oldattr==7&&eq(old,buf,size))return 0;
    if(!RT||!RT->SetVariable)return 3;
    int irq=firmware_enter();
    EFI_STATUS s=RT->SetVariable(name,&boot_global,size?7:0,size,(VOID*)buf);
    boot_variable_leave(irq);
    if(EFI_ERROR(s))return 3;
    UINT8 check[128];attr=0;
    int n=lab_boot_read(kind,0,check,sizeof(check),&attr);
    if(!size)return n==-1?0:4;
    return n==(int)size&&attr==7&&eq(check,buf,size)?0:4;
}
