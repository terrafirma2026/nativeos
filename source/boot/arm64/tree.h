// Decode simple-bus register windows from the firmware description.
// PCI ranges are a separate address space. Do not treat them as CPU addresses.
#include <libfdt.h>
#include <string.h>
#include "../../drivers/storage/arm.h"
static inline const fdt32_t *dt_cells(const void *dt,int n,const char *key,unsigned count){
    int len;
    const fdt32_t *p=n>=0?fdt_getprop(dt,n,key,&len):NULL;
    return p&&len==4*count?p:NULL;
}
static uint64_t cells(const fdt32_t *p,int n){
    return n==2?((uint64_t)fdt32_to_cpu(p[0])<<32)|fdt32_to_cpu(p[1]):fdt32_to_cpu(p[0]);
}
static uintptr_t reg_range(const void *dt,int node,int index,uint64_t *length){
    if(node<0||index<0)return 0;
    int bus=fdt_parent_offset(dt,node),len;
    if(bus<0)return 0;
    if(bus&&bus==fdt_path_offset(dt,"/chosen"))bus=0;
    int a=fdt_address_cells(dt,bus),s=fdt_size_cells(dt,bus);
    const fdt32_t *r=fdt_getprop(dt,node,"reg",&len);
    if(!r||a<1||a>2||s<1||s>2||len/4/(a+s)<=index)return 0;
    r+=index*(a+s);
    uint64_t addr=cells(r,a),bytes=cells(r+a,s);
    if(!bytes||addr+bytes<addr)return 0;
    if(length)*length=bytes;
    if(!bus)return addr;
    if(fdt_parent_offset(dt,bus)!=0)return 0;
    int b=fdt_address_cells(dt,0);
    const fdt32_t *p=fdt_getprop(dt,bus,"ranges",&len);
    if(!p||b<1||b>2)return 0;
    if(!len)return addr;
    int stride=a+b+s;
    for(int i=0;i+stride<=len/4;i+=stride){
        uint64_t start=cells(p+i,a),base=cells(p+i+a,b),size=cells(p+i+a+b,s);
        if(addr>=start&&bytes<=size&&addr-start<=size-bytes&&addr-start<=UINT64_MAX-base)
            return base+(addr-start);
    }
    return 0;
}
static inline uintptr_t reg_address(const void *dt,int node,int index){
    return reg_range(dt,node,index,NULL);
}
static int enabled_node(const void *dt,int node){
    if(node<0)return 0;
    int n;
    const char *s=fdt_getprop(dt,node,"status",&n);
    return !s||(n==5&&!memcmp(s,"okay",5))||(n==3&&!memcmp(s,"ok",3));
}
// GIC shared peripherals use one level-high route. Four-cell bindings
// reserve their last cell for PPI partitions and must leave it zero here.
static unsigned spi_at(const void *dt,int node,int index){
    if(node<0||index<0)return 0;
    int bus=node,len;
    while(bus>=0){
        const fdt32_t *ph=fdt_getprop(dt,bus,"interrupt-parent",&len);
        if(ph){
            if(len!=4)return 0;
            bus=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(*ph));
            break;
        }
        bus=fdt_parent_offset(dt,bus);
    }
    if(!enabled_node(dt,bus)||(fdt_node_check_compatible(dt,bus,"arm,gic-v3")&&
       fdt_node_check_compatible(dt,bus,"arm,gic-400")))return 0;
    const fdt32_t *v=fdt_getprop(dt,bus,"#interrupt-cells",&len);
    if(!v||len!=4)return 0;
    unsigned stride=fdt32_to_cpu(*v);
    const fdt32_t *r=fdt_getprop(dt,node,"interrupts",&len);
    if(!r||(stride!=3&&stride!=4)||len%(4*stride)||index>=len/(4*stride))return 0;
    r+=index*stride;
    if(r[0]||fdt32_to_cpu(r[2])!=4||(stride==4&&r[3]))return 0;
    unsigned line=fdt32_to_cpu(r[1]);
    return line<988?32+line:0;
}
static inline unsigned spi(const void *dt,int node){
    return spi_at(dt,node,0);
}
static inline unsigned named_spi(const void *dt,int node,const char *name){
    return node<0?0:spi_at(dt,node,fdt_stringlist_search(dt,node,"interrupt-names",name));
}
// A total byte count cannot establish that the image and DMA pool fit in a bank.
static uint64_t tree_ram_span(const void *dt,uint64_t begin,uint64_t end){
    int fits=begin==end;
    uint64_t bytes=0;
    int a=fdt_address_cells(dt,0),s=fdt_size_cells(dt,0),node,len;
    if((a==1||a==2)&&(s==1||s==2)){
        fdt_for_each_subnode(node,dt,0){
            const char *kind=fdt_getprop(dt,node,"device_type",&len);
            if(!kind||len!=7||memcmp(kind,"memory",7)||!enabled_node(dt,node))continue;
            const fdt32_t *p=fdt_getprop(dt,node,"reg",&len);
            if(!p||len%(4*(a+s)))continue;
            for(int j=0;j<len/4;j+=a+s){
                uint64_t base=cells(p+j,a),size=cells(p+j+a,s);
                if(size>UINT64_MAX-base||size>UINT64_MAX-bytes)return 0;
                if(base<=begin&&base+size>=end)fits=1;
                bytes+=size;
            }
        }
    }
    return fits?bytes:0;
}
static inline uint64_t tree_ram(const void *dt){return tree_ram_span(dt,0,0);}
static inline uint32_t prop(const void *dt,int node,const char *name){
    int n;
    const fdt32_t *v=fdt_getprop(dt,node,name,&n);
    return v&&n==4?fdt32_to_cpu(*v):0;
}
static inline int match(const void *dt,int node,const char *name,const char *value){
    int n;
    const char *s=fdt_getprop(dt,node,name,&n);
    return s&&n==strlen(value)+1&&!memcmp(s,value,n);
}
// Live never claims a workspace left attached from a previous installation.
static inline unsigned tree_workspace(const void *dt,char disk_id[16]){
    int chosen=fdt_path_offset(dt,"/chosen"),length;
    const char *cmd=chosen<0?NULL:fdt_getprop(dt,chosen,"bootargs",&length);
    const char key[]="native.workspace=";
    unsigned workspace=0;
    while(cmd&&length>1){
        int n=0;
        while(n<length&&cmd[n]&&cmd[n]!=' ')n++;
        if(n>=length)break;
        if(n>=sizeof key-1&&!memcmp(cmd,key,sizeof key-1)){
            const char *v=cmd+sizeof key-1;
            if(workspace)return 0;
            int size=n-(sizeof key-1);
            if(size==2&&!memcmp(v,"sd",2))workspace=CARD_SD;
            else{
                if(size==19&&!memcmp(v,"sd-",3))workspace=CARD_SDHC;
                else if(size==20&&!memcmp(v,"usb-",4))workspace=ARM_USB;
                else if(size==21&&!memcmp(v,"nvme-",5))workspace=ARM_NVME;
                else if(size==21&&!memcmp(v,"emmc-",5))workspace=CARD_EMMC;
                else return 0;
                memcpy(disk_id,cmd+n-16,16);
                for(unsigned j=0;j<16;j++){
                    char c=disk_id[j];
                    if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return 0;
                }
            }
        }
        if(!cmd[n])break;
        cmd+=n+1;length-=n+1;
    }
    return workspace;
}

// Optional endpoint-zero profile for a firmware-selected peripheral.
static inline void tree_usb_identity(const void *dt,int chosen,uint16_t *vid,uint16_t *pid){
    *vid=*pid=0;
    if(chosen<0)return;
    int size;
    const fdt32_t *id=fdt_getprop(dt,chosen,"native,usb-identity",&size);
    if(!id||size!=8)return;
    unsigned vendor=fdt32_to_cpu(id[0]),product=fdt32_to_cpu(id[1]);
    if(!vendor||vendor>=65535||product>65535)return;
    *vid=vendor;*pid=product;
}
static inline int tree_console(const void *dt,int chosen,uint8_t out[64]){
    int length;
    const void *keys=chosen<0?NULL:fdt_getprop(dt,chosen,"native,console-keys",&length);
    const uint8_t empty[32]={0};
    int valid=keys&&length==64&&memcmp(keys,empty,32)&&memcmp((const uint8_t *)keys+32,empty,32);
    if(valid)memcpy(out,keys,64);
    return valid;
}
