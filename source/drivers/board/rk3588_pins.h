// RK3588 BUS_IOC groups used by HDMI and PWM. GPIO0 has a separate
// PMU mux. Only the first 18 GPIO4 pads belong to VCCIO6.
#ifndef RK3588_PINS_H
#define RK3588_PINS_H
enum { RK_SCHMITT=255 }; // enable the input buffer without changing drive strength
typedef struct {
    uint8_t bank,mux,count;
    struct {uint8_t pin,drive;} pad[3];
} RkPins;
static uintptr_t rk_gpio(unsigned bank){return 0xfec10000+0x10000*bank;}
static int rk_gpio_node(const void *dt,unsigned bank){
    char name[]="gpio0";name[4]+=bank;
    int node=fdt_path_offset(dt,name);
    const fdt32_t *c=dt_cells(dt,node,"clocks",4);
    return c&&rk_clock_source(c[0])&&fdt32_to_cpu(c[1])==113+2*bank&&
           !fdt_node_check_compatible(dt,node,"rockchip,gpio-bank")&&
           rk_window(dt,node,0,rk_gpio(bank),0x7c);
}
// Device-tree phandles and their order can change between boot media.
static int rk_pins_declared(const void *dt,int node,const RkPins *g){
    int len,ctl=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-pinctrl");
    if(!enabled_node(dt,ctl)||!rk_gpio_node(dt,g->bank)||
       fdt_stringlist_search(dt,node,"pinctrl-names","default")!=0)return 0;
    int io=fdt_node_offset_by_phandle(dt,prop(dt,ctl,"rockchip,grf"));
    if(!rk_window(dt,io,0,0xfd5f0000,0xc24c)||
       fdt_node_check_compatible(dt,io,"rockchip,rk3588-ioc"))return 0;
    const fdt32_t *groups=fdt_getprop(dt,node,"pinctrl-0",&len);
    if(!groups||len%4)return 0;
    unsigned found=0;
    for(int n=0;n<len/4;n++){
        int group=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(groups[n])),bytes;
        if(!enabled_node(dt,group)||fdt_parent_offset(dt,fdt_parent_offset(dt,group))!=ctl)return 0;
        const fdt32_t *p=fdt_getprop(dt,group,"rockchip,pins",&bytes);
        if(!p||bytes%16)return 0;
        for(;bytes;bytes-=16,p+=4){
            if(fdt32_to_cpu(p[0])!=g->bank)continue;
            for(unsigned j=0;j<g->count;j++){
                if(fdt32_to_cpu(p[1])!=g->pad[j].pin)continue;
                int cfg=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(p[3]));
                if((found&(1u<<j))||fdt32_to_cpu(p[2])!=g->mux||!enabled_node(dt,cfg)||
                   !fdt_getprop(dt,cfg,"bias-disable",NULL)||
                   prop(dt,cfg,"drive-strength")!=(g->pad[j].drive==RK_SCHMITT?0:g->pad[j].drive)||
                   !!fdt_getprop(dt,cfg,"input-schmitt-enable",NULL)!=!!g->pad[j].drive)return 0;
                found|=1u<<j;
            }
        }
    }
    return found==(1u<<g->count)-1;
}
static unsigned rk_gpio_gate(unsigned bank){return bank==1?16:17;}
static unsigned rk_gpio_bit(unsigned bank){return bank==1?0x4000:1u<<(2*bank-4);}
static int rk_gpio_live(unsigned bank){
    unsigned gate=rk_gpio_gate(bank),mask=rk_gpio_bit(bank);
    return rk_clocks(1,2)&&!(read32(rk.cru+0xa00+4*gate)&(3*mask));
}
static int rk_gpio_free(unsigned bank,unsigned pins){
    if(!rk_gpio_live(bank))return 0;
    unsigned gate=rk_gpio_gate(bank),mask=rk_gpio_bit(bank);
    unsigned saved=rk_ungate(gate,mask);
    int free=rk_clocks(gate,mask);
    for(unsigned h=0;free&&pins;h+=4,pins>>=16){
        uintptr_t b=rk_gpio(bank)+h;
        if((pins&65535)&&((read32(b+8)|read32(b+16))&pins&65535))free=0;
    }
    rk_regate(gate,saved);
    return free;
}
static uintptr_t rk_mux_reg(unsigned bank,unsigned pin){
    return 0xfd5f8000+bank*32+(pin&~3u);
}
static unsigned rk_mux(unsigned bank,unsigned pin){
    return (read32(rk_mux_reg(bank,pin))>>(4*(pin&3)))&15;
}
static int rk_pins_ready(const RkPins *g){
    for(unsigned j=0;j<g->count;j++)if(rk_mux(g->bank,g->pad[j].pin)!=g->mux)return 0;
    return 1;
}
// Each write records only the fields we own. Undo in reverse order on
// failed readback, including changes to the neighbouring GRF controls.
typedef struct {
    unsigned n;
    struct {uint32_t addr;uint16_t mask,old;} saved[16];
} RkPinChange;
static void rk_pins_undo(RkPinChange *c){
    while(c->n){
        unsigned n=--c->n;
        rk_bits(c->saved[n].addr,c->saved[n].mask,c->saved[n].old);
    }
}
static int rk_field(RkPinChange *c,uint32_t addr,unsigned mask,unsigned val){
    unsigned old=read32(addr)&mask;
    if(old==val)return 1;
    if(c->n==sizeof c->saved/sizeof *c->saved)return 0;
    unsigned j=c->n++;
    c->saved[j].addr=addr;c->saved[j].mask=mask;c->saved[j].old=old;
    rk_bits(addr,mask,val);
    return (read32(addr)&mask)==val;
}
static int rk_pins_apply(RkPinChange *c,const RkPins *g){
    unsigned bank=g->bank,pins=0;
    if((bank!=1&&bank!=3&&bank!=4)||!g->count||g->count>3)return 0;
    for(unsigned j=0;j<g->count;j++){
        unsigned p=g->pad[j].pin;
        if(p>=(bank==4?18:32))return 0;
        unsigned mux=rk_mux(bank,p);
        if(mux==g->mux)continue;
        if(mux)return 0;
        pins|=1u<<p;
    }
    if(!pins)return 1;
    if(!rk_gpio_free(bank,pins))return 0;
    unsigned io=bank==1?0xfd5f9000:bank==3?0xfd5fa000:0xfd5fc000;
    for(unsigned j=0;j<g->count;j++){
        unsigned p=g->pad[j].pin,drive=g->pad[j].drive;
        if(!(pins&(1u<<p)))continue;
        unsigned reg=io+16*bank+4*(p/8),bit=p&7,shift=4*(p&3);
        if(!rk_field(c,reg+0x100,3u<<(2*bit),0))return 0;
        if(drive&&(!rk_field(c,reg+0x200,1u<<bit,1u<<bit)||
           (drive!=RK_SCHMITT&&!rk_field(c,io+32*bank+(p&~3u),15u<<shift,drive<<shift))))return 0;
    }
    for(unsigned j=0;j<g->count;j++){
        unsigned p=g->pad[j].pin,shift=4*(p&3);
        if((pins&(1u<<p))&&!rk_field(c,rk_mux_reg(bank,p),15u<<shift,g->mux<<shift))return 0;
    }
    return 1;
}
static int rk_pins_set(const RkPins *g){
    RkPinChange c={0};
    if(rk_pins_apply(&c,g))return 1;
    rk_pins_undo(&c);
    return 0;
}
#endif
