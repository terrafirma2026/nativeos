// Decode simple-bus register windows from the firmware description.
// PCI ranges are a separate address space. Do not treat them as CPU addresses.
#include <libfdt.h>
#include <string.h>
typedef struct {
    uintptr_t mbox,uart,gic,cpu,sd,pm,usb,genet,avs,gpio,rng,i2c,spi;
    unsigned i2c_irq,spi_irq,act_pin,act_low;
    uintptr_t dma;
    unsigned dma_mask,dma_irq[7];
    int32_t slope,offset;
    uint32_t uart_irq,sd_irq,usb_irq,genet_irq,phy;
    unsigned peripheral;
    uint16_t usb_vid,usb_pid;
    uint8_t mac[6],keys[64];
    unsigned console;
    unsigned cpu_mask,workspace;
    uintptr_t release[4];
    char usb_id[16];
    uint64_t ram;
} PiDevices;
static uint64_t cells(const fdt32_t *p,int n){
    return n==2?((uint64_t)fdt32_to_cpu(p[0])<<32)|fdt32_to_cpu(p[1]):fdt32_to_cpu(p[0]);
}
static uintptr_t reg_address(const void *dt,int node,int index){
    if(node<0)return 0;
    int bus=fdt_parent_offset(dt,node),len;
    if(bus<0)return 0;
    int a=fdt_address_cells(dt,bus),s=fdt_size_cells(dt,bus);
    const fdt32_t *r=fdt_getprop(dt,node,"reg",&len);
    if(!r||a<1||a>2||s<1||s>2||len<4*(index+1)*(a+s))return 0;
    r+=index*(a+s);
    uint64_t addr=cells(r,a),bytes=cells(r+a,s);
    if(!bytes||addr+bytes<addr)return 0;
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
static unsigned spi(const void *dt,int node){
    if(node<0)return 0;
    int len;
    const fdt32_t *r=fdt_getprop(dt,node,"interrupts",&len);
    return r&&len>=12&&!r[0]&&fdt32_to_cpu(r[1])<988?32+fdt32_to_cpu(r[1]):0;
}
static int enabled_node(const void *dt,int node){
    if(node<0)return 0;
    int n;
    const char *s=fdt_getprop(dt,node,"status",&n);
    return !s||(n==5&&!memcmp(s,"okay",5))||(n==3&&!memcmp(s,"ok",3));
}
// Only claim ALT0 groups on the standard connector. Skip remapped buses.
static int header_pins(const void *dt,int bus,unsigned first,unsigned count){
    int n;
    const fdt32_t *p=fdt_getprop(dt,bus,"pinctrl-0",&n);
    if(!p||n<4)return 0;
    int node=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(*p));
    if(node<0)return 0;
    p=fdt_getprop(dt,node,"brcm,function",&n);
    if(!p||n!=4||fdt32_to_cpu(*p)!=4)return 0;
    p=fdt_getprop(dt,node,"brcm,pins",&n);
    if(!p||n!=4*(int)count)return 0;
    for(unsigned i=0;i<count;i++)if(fdt32_to_cpu(p[i])!=first+i)return 0;
    return 1;
}
// Only bind explicitly described devices on the 40-pin header.
static void header_devices(const void *dt,PiDevices *d){
    int gpio=fdt_path_offset(dt,"gpio");
    if(!enabled_node(dt,gpio)||fdt_node_check_compatible(dt,gpio,"brcm,bcm2711-gpio"))return;
    d->gpio=reg_address(dt,gpio,0);
    if(!d->gpio)return;
    int n,led=fdt_path_offset(dt,"/leds/led-act");
    const fdt32_t *p=enabled_node(dt,led)?fdt_getprop(dt,led,"gpios",&n):NULL;
    uint32_t controller=fdt_get_phandle(dt,gpio);
    if(p&&n==12&&controller&&fdt32_to_cpu(p[0])==controller&&
       fdt32_to_cpu(p[1])==42&&fdt32_to_cpu(p[2])<=1){
        d->act_pin=42;d->act_low=fdt32_to_cpu(p[2]);
    }
    int bus=fdt_path_offset(dt,"i2c1"),node;
    if(enabled_node(dt,bus)&&header_pins(dt,bus,2,2)&&!fdt_node_check_compatible(dt,bus,"brcm,bcm2835-i2c")){
        fdt_for_each_subnode(node,dt,bus){
            p=fdt_getprop(dt,node,"reg",&n);
            if(!p||n!=4||fdt32_to_cpu(*p)!=0x68||!enabled_node(dt,node))continue;
            if(fdt_node_check_compatible(dt,node,"dallas,ds1307")&&
               fdt_node_check_compatible(dt,node,"dallas,ds1338")&&
               fdt_node_check_compatible(dt,node,"maxim,ds1338"))continue;
            d->i2c=reg_address(dt,bus,0);d->i2c_irq=spi(dt,bus);
        }
    }
    bus=fdt_path_offset(dt,"spi0");
    if(!enabled_node(dt,bus)||!header_pins(dt,bus,9,3)||fdt_node_check_compatible(dt,bus,"brcm,bcm2835-spi"))return;
    p=fdt_getprop(dt,bus,"cs-gpios",&n);
    if(p&&(n<12||!controller||fdt32_to_cpu(p[0])!=controller||
           fdt32_to_cpu(p[1])!=8||fdt32_to_cpu(p[2])!=1))return;
    fdt_for_each_subnode(node,dt,bus){
        p=fdt_getprop(dt,node,"reg",&n);
        if(!p||n!=4||*p||!enabled_node(dt,node))continue;
        if(fdt_node_check_compatible(dt,node,"jedec,spi-nor")||
           fdt_getprop(dt,node,"spi-cs-high",NULL)||fdt_getprop(dt,node,"spi-cpol",NULL)||
           fdt_getprop(dt,node,"spi-cpha",NULL))return;
        d->spi=reg_address(dt,bus,0);d->spi_irq=spi(dt,bus);
    }
}
static int pi_discover(const void *dt,PiDevices *d){
    if(!dt||fdt_check_header(dt))return 0;
    if(fdt_node_check_compatible(dt,0,"raspberrypi,4-model-b")||
       fdt_node_check_compatible(dt,0,"brcm,bcm2711"))return 0;
    // A Live boot must never claim a persistent card left in the SD slot.
    int chosen=fdt_path_offset(dt,"/chosen"),length;
    const void *keys=chosen<0?NULL:fdt_getprop(dt,chosen,"native,console-keys",&length);
    const uint8_t empty[32]={0};
    d->console=keys&&length==64&&memcmp(keys,empty,32)&&memcmp((const uint8_t *)keys+32,empty,32);
    if(d->console)memcpy(d->keys,keys,64);
    const char *cmd=chosen<0?NULL:fdt_getprop(dt,chosen,"bootargs",&length);
    const char key[]="native.workspace=";
    d->workspace=0;
    while(cmd&&length>1){
        int n=0;
        while(n<length&&cmd[n]&&cmd[n]!=' ')n++;
        if(n>=length)break;
        if(n>=sizeof key-1&&!memcmp(cmd,key,sizeof key-1)){
            const char *v=cmd+sizeof key-1;
            if(d->workspace){d->workspace=0;break;}
            if(n==sizeof key+1&&!memcmp(v,"sd",2))d->workspace=1;
            else if(n==sizeof key+19&&!memcmp(v,"usb-",4)){
                d->workspace=2;
                memcpy(d->usb_id,v+4,16);
                for(unsigned j=0;j<16;j++){
                    char c=d->usb_id[j];
                    if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))d->workspace=0;
                }
                if(!d->workspace)break;
            }else break;
        }
        if(!cmd[n])break;
        cmd+=n+1;length-=n+1;
    }
    header_devices(dt,d);
    // Only full DMA channels with dedicated SPIs and a direct low-RAM alias.
    int dma=fdt_node_offset_by_compatible(dt,-1,"brcm,bcm2835-dma");
    if(enabled_node(dt,dma)){
        int n,bus=fdt_parent_offset(dt,dma);
        const fdt32_t *map=fdt_getprop(dt,bus,"dma-ranges",&n);
        const fdt32_t *reg=fdt_getprop(dt,dma,"reg",&length);
        if(map&&n>=16&&reg&&length==8&&fdt32_to_cpu(reg[1])>=0x700&&
           fdt_address_cells(dt,bus)==1&&fdt_size_cells(dt,bus)==1&&fdt_address_cells(dt,0)==2&&
           cells(map,1)==0xc0000000&&!cells(map+1,2)&&cells(map+3,1)==0x40000000){
            d->dma=reg_address(dt,dma,0);
            const fdt32_t *mask=fdt_getprop(dt,dma,"brcm,dma-channel-mask",&n);
            unsigned allowed=mask&&n==4?fdt32_to_cpu(*mask):0;
            const fdt32_t *irqs=fdt_getprop(dt,dma,"interrupts",&n);
            for(int i=0;irqs&&i<7&&n>=12*(i+1);i++){
                const fdt32_t *irq=irqs+3*i;
                if(!(allowed&(1u<<i))||irq[0]||cells(irq+1,1)!=80u+i||cells(irq+2,1)!=4)continue;
                d->dma_irq[i]=112+i;
                d->dma_mask|=1u<<i;
            }
        }
    }
    int rng=fdt_node_offset_by_compatible(dt,-1,"brcm,bcm2711-rng200");
    if(enabled_node(dt,rng))d->rng=reg_address(dt,rng,0);
    int g=fdt_node_offset_by_compatible(dt,-1,"arm,gic-400");
    int u=fdt_path_offset(dt,"uart0");
    if(!enabled_node(dt,u)||fdt_node_check_compatible(dt,u,"arm,pl011"))u=-1;
    int sd=fdt_path_offset(dt,"mmc0");
    d->uart=reg_address(dt,u,0);d->uart_irq=spi(dt,u);
    d->mbox=reg_address(dt,fdt_node_offset_by_compatible(dt,-1,"brcm,bcm2835-mbox"),0);
    d->gic=reg_address(dt,g,0);d->cpu=reg_address(dt,g,1);
    if(enabled_node(dt,sd)&&(!fdt_node_check_compatible(dt,sd,"brcm,bcm2711-emmc2")||
       !fdt_node_check_compatible(dt,sd,"brcm,bcm2835-sdhci"))){
        d->sd=reg_address(dt,sd,0);d->sd_irq=spi(dt,sd);
    }
    d->pm=reg_address(dt,fdt_node_offset_by_compatible(dt,-1,"brcm,bcm2835-pm-wdt"),0);
    int thermal=fdt_node_offset_by_compatible(dt,-1,"brcm,bcm2711-thermal");
    int zone=fdt_path_offset(dt,"/thermal-zones/cpu-thermal"),size;
    if(enabled_node(dt,thermal)&&zone>=0){
        const fdt32_t *coeff=fdt_getprop(dt,zone,"coefficients",&size);
        if(coeff&&size==8){
            d->avs=reg_address(dt,fdt_parent_offset(dt,thermal),0);
            d->slope=fdt32_to_cpu(coeff[0]);d->offset=fdt32_to_cpu(coeff[1]);
        }
    }
    int nic=fdt_node_offset_by_compatible(dt,-1,"brcm,bcm2711-genet-v5");
    if(enabled_node(dt,nic)){
        int n;
        const fdt32_t *ref=fdt_getprop(dt,nic,"phy-handle",&n);
        int phy=ref&&n==4?fdt_node_offset_by_phandle(dt,fdt32_to_cpu(*ref)):-1;
        const fdt32_t *reg=phy>=0?fdt_getprop(dt,phy,"reg",&n):NULL;
        d->phy=reg&&n==4?fdt32_to_cpu(*reg):32;
        d->genet=reg_address(dt,nic,0);d->genet_irq=spi(dt,nic);
        const void *mac=fdt_getprop(dt,nic,"local-mac-address",&n);
        if(!mac)mac=fdt_getprop(dt,nic,"mac-address",&n);
        if(mac&&n==6)memcpy(d->mac,mac,6);
    }
    int usb=fdt_node_offset_by_compatible(dt,-1,"brcm,bcm2835-usb");
    if(usb<0)usb=fdt_node_offset_by_compatible(dt,-1,"brcm,bcm2708-usb");
    if(enabled_node(dt,usb)){
        int n;
        const char *role=fdt_getprop(dt,usb,"dr_mode",&n);
        d->peripheral=role&&n==11&&!memcmp(role,"peripheral",11);
        if(d->peripheral&&chosen>=0){
            int size;
            const fdt32_t *id=fdt_getprop(dt,chosen,"native,usb-identity",&size);
            if(id&&size==8&&fdt32_to_cpu(id[0])>0&&fdt32_to_cpu(id[0])<65535&&
               fdt32_to_cpu(id[1])<=65535){
                d->usb_vid=fdt32_to_cpu(id[0]);d->usb_pid=fdt32_to_cpu(id[1]);
            }
        }
        if(!role||d->peripheral||(n==5&&!memcmp(role,"host",5))||(n==4&&!memcmp(role,"otg",4))){
            d->usb=reg_address(dt,usb,0);d->usb_irq=spi(dt,usb);
        }
    }
    int a=fdt_address_cells(dt,0),s=fdt_size_cells(dt,0),node,len;
    d->cpu_mask=1; // Core 0 is already running.
    int cpus=fdt_path_offset(dt,"/cpus");
    if(cpus>=0)fdt_for_each_subnode(node,dt,cpus){
        const char *kind=fdt_getprop(dt,node,"device_type",&len);
        if(!kind||len!=4||memcmp(kind,"cpu",4))continue;
        if(!enabled_node(dt,node))continue;
        const fdt32_t *reg=fdt_getprop(dt,node,"reg",&len);
        if(!reg||len!=4)continue;
        unsigned id=fdt32_to_cpu(*reg);
        if(!id||id>=sizeof d->release/sizeof *d->release)continue;
        d->cpu_mask|=1u<<id;
        const char *method=fdt_getprop(dt,node,"enable-method",&len);
        if(!method||len!=11||memcmp(method,"spin-table",11))continue;
        const fdt32_t *slot=fdt_getprop(dt,node,"cpu-release-addr",&len);
        // Only the reserved BCM2711 firmware mailbox for this CPU is writable.
        if(slot&&len==8&&cells(slot,2)==0xd8+8*id)d->release[id]=cells(slot,2);
    }
    if(a==2&&(s==1||s==2)){
        fdt_for_each_subnode(node,dt,0){
            const char *kind=fdt_getprop(dt,node,"device_type",&len);
            if(!kind||len!=7||memcmp(kind,"memory",7))continue;
            const fdt32_t *p=fdt_getprop(dt,node,"reg",&len);
            for(int j=0;p&&j+a+s<=len/4;j+=a+s)d->ram+=cells(p+j+a,s);
        }
    }
    return 1;
}
