// Private snapshots on the data volume, outside the exported /workspace.
// Only final names are discoverable. A torn staging file cannot be loaded.
#define DRIVER_DIR "0:/Drivers"
static void driver_path(char *p,unsigned n){
    strcpy(p,DRIVER_DIR "/000.NXD");
    char *d=p+sizeof DRIVER_DIR;
    d[0]+=n/100;d[1]+=n/10%10;d[2]+=n%10;
}
int ws_driver_scan(uint8_t *entries,unsigned cap){
    if(!ready)return 0;
    VOLUME_LIVE(0,0);
    DIR dir;
    FRESULT r=f_opendir(&dir,DRIVER_DIR);
    if(r!=FR_OK)return r==FR_NO_PATH;
    FILINFO item;
    while((r=f_readdir(&dir,&item))==FR_OK&&item.fname[0]){
        const char *s=item.fname;
        if(item.fattrib&AM_DIR||strlen(s)!=7||s[3]!='.'||
           ff_wtoupper(s[4])!='N'||ff_wtoupper(s[5])!='X'||ff_wtoupper(s[6])!='D')continue;
        unsigned id=0;
        for(unsigned i=0;i<3;i++){
            if(s[i]<'0'||s[i]>'9'){id=0;break;}
            id=10*id+s[i]-'0';
        }
        if(id&&id<=cap)entries[id-1]=1;
    }
    return f_closedir(&dir)==FR_OK&&r==FR_OK;
}
unsigned ws_driver_read(unsigned id,uint8_t *data,unsigned cap){
    if(!ready||!id||id>999)return 0;
    VOLUME_LIVE(0,0);
    char path[32];driver_path(path,id);
    FIL file;
    if(f_open(&file,path,FA_READ)!=FR_OK)return 0;
    UINT n=0;
    int ok=f_size(&file)<=cap&&f_read(&file,data,cap,&n)==FR_OK&&n==f_size(&file);
    return f_close(&file)==FR_OK&&ok?n:0;
}
int ws_driver_write(unsigned id,const uint8_t *data,unsigned n){
    if(!ready||!id||id>999)return 0;
    VOLUME_LIVE(0,0);
    char path[32];driver_path(path,id);
    if(!data){
        int removed=f_unlink(path)==FR_OK;
        space_refresh(0);return removed;
    }
    FRESULT r=f_mkdir(DRIVER_DIR);
    if(r!=FR_OK&&r!=FR_EXIST)return 0;
    const char *tmp=DRIVER_DIR "/PENDING.TMP";
    FIL file;UINT done=0;
    if(f_open(&file,tmp,FA_WRITE|FA_CREATE_ALWAYS)!=FR_OK)return 0;
    int ok=f_write(&file,data,n,&done)==FR_OK&&done==n;
    if(f_close(&file)!=FR_OK)ok=0;
    if(ok&&(ok=f_open(&file,tmp,FA_READ)==FR_OK)){
        uint8_t block[512];
        for(unsigned i=0;ok&&i<n;i+=sizeof block){
            unsigned part=n-i<sizeof block?n-i:sizeof block;
            ok=f_read(&file,block,part,&done)==FR_OK&&done==part&&!memcmp(block,data+i,part);
        }
        if(f_close(&file)!=FR_OK)ok=0;
    }
    ok=ok&&f_rename(tmp,path)==FR_OK;
    if(!ok)f_unlink(tmp);
    space_refresh(0);
    return ok;
}
#undef DRIVER_DIR
