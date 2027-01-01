// Development EFI console only. The platform adapter owns variable I/O.
int lab_boot_read(unsigned,unsigned,uint8_t *,unsigned,unsigned *);
int lab_boot_write(unsigned,const uint8_t *,unsigned);
static int boot_id(Span s){
    if(s.n!=4)return -1;
    unsigned id=0;
    for(unsigned i=0;i<4;i++){
        unsigned c=(unsigned char)s.p[i];
        if(c>='0'&&c<='9')c-='0';
        else if((c|32)>='a'&&(c|32)<='f')c=(c|32)-'a'+10;
        else return -1;
        id=id*16+c;
    }
    return id;
}
static void boot_hex(Report *r,unsigned id){
    char text[5]={0};
    for(unsigned i=0;i<4;i++)text[i]="0123456789ABCDEF"[(id>>(12-i*4))&15];
    SAY(text);
}
static void boot_entry(Report *r,unsigned id){
    uint8_t data[4096];
    unsigned attr;
    int n=lab_boot_read(3,id,data,sizeof data,&attr);
    SAY("Boot");boot_hex(r,id);
    if(n<6||n>(int)sizeof data){SAY(" unavailable\r\n");return;}
    SAY(data[0]&1?" active ":" inactive ");
    for(int i=6;i+1<n&&r->n+512<r->cap;i+=2){
        unsigned c=data[i]+256u*data[i+1];
        if(!c)break;
        r->dst[r->n++]=c>=32&&c<127?c:'?';
    }
    ENDL();
}
static void boot_list(Report *r,unsigned kind,const uint8_t *data,int n){
    static const char *const labels[]={"BootOrder","BootNext","BootCurrent"};
    SAY(labels[kind]);
    if(n<0)SAY(" unavailable");
    else if(!n)SAY(" unset");
    for(int i=0;i<n;i+=2){SAY(" ");boot_hex(r,data[i]+256u*data[i+1]);}
    ENDL();
}
static unsigned boot_reply(Span line,Report *r){
    uint8_t data[128]={0};
    token(&line);
    Span action=token(&line);
    if(IS(action,"order")||IS(action,"next")||IS(action,"clear-next")){
        unsigned kind=!IS(action,"order"),n=0;
        for(;;){
            Span arg=token(&line);
            if(!arg.n)break;
            int id=boot_id(arg);
            if(id<0){SAY("Use four hexadecimal digits per entry.\r\n");return 1;}
            if(IS(action,"clear-next")||n==sizeof data){SAY("Invalid argument count.\r\n");return 1;}
            data[n++]=id;data[n++]=id>>8;
        }
        if((!kind&&!n)||(IS(action,"next")&&n!=2)){
            SAY("Use boot order 0000 0001 or boot next 0000.\r\n");return 1;
        }
        int rc=lab_boot_write(kind,data,n);
        if(rc){
            SAY("Boot variable update failed (");
            if(rc<0)SAY("-");
            DEC(rc<0?0u-(unsigned)rc:(unsigned)rc);
            SAY(").\r\n");return 1;
        }
        SAY("Written and read-back verified.\r\n");
        boot_list(r,kind,data,n);
    }else if(IS(action,"entry")){
        int id=boot_id(token(&line));
        if(id<0){SAY("Use boot entry 0000.\r\n");return 1;}
        boot_entry(r,id);
    }else if(!action.n||IS(action,"list")||IS(action,"verify")){
        for(int kind=2;kind>=0;kind--){
            unsigned attr;
            int n=lab_boot_read(kind,0,data,sizeof data,&attr);
            if(n==-1)n=0;
            else if(n<=0||n>128||(n&1))n=-1;
            boot_list(r,kind,data,n);
            if(!kind)for(int i=0;i<n&&r->n+512<r->cap;i+=2)
                boot_entry(r,data[i]+256u*data[i+1]);
        }
    }else{
        SAY("boot [list|verify|entry XXXX|order XXXX ...|next XXXX|clear-next]\r\n");return 1;
    }
    return 0;
}
