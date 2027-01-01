#include <assert.h>
#include <stdio.h>
#include "tree.h"
#include "drivers/gpu/simplefb.h"

#include "board.h"
static RkBoard hw;
static unsigned arm_count;
static struct {unsigned irq,id,bdf,parent;uintptr_t base;const char *name,*driver;} arm_device[ARM_DEVICES];
static uint32_t analog[0x164/4],adc_route,adc_access,adc_writes;
static uint32_t grf[1024],gpio[64],display_regs[0x8000/4],pmu[256],cru[1024];
static unsigned video_writes,video_reads,vop_grf,drop_pin;
static uint32_t mc[0x2800/4];
static unsigned mc_reads,mc_writes,mc_route,mc_drop,mc_carry;
static unsigned mc_fail,mc_updates,mc_bells;
static uint32_t i2c7[0x220/4],sai[16],dma0[1024],audio_routes;
static uint32_t sai_out[2][16],sai7[16],dma2[1024],digital_routes;
static void gic_mask(unsigned id){if(id==122||id==123){digital_routes&=~(1u<<(id-122));return;}if(id==118||id==119){audio_routes&=~(1u<<(id-118));return;}assert(id>=124&&id<=126);mc_route&=~(1u<<(126-id));}
static uint32_t tx[2][0x3030/4],tx_vo[10],ddc_mux[3];
static unsigned tx_access;
static uint32_t txphy[2][0x800],phygrf[2][33];
static uint32_t input[0x6000/4],mux_d[2],vo_grf;
static uint8_t edid[256];
static unsigned input_reads,input_writes,edid_bytes,phy_writes;
static uint32_t ts[256],pwm[4],pmuclk[1024],mux3,pull3,gpio3[64],gpio4[64],pads[0x10000/4],drop_pad;
static unsigned sensor_reads,sensor_writes,pwm_writes,no_alarm;
static uint32_t dbi[16],pcie[256],smmu[32],atu[0x224/4],config[1024];
static uint32_t bar_mask[6],endpoint_regs[32];
static uintptr_t dropped;
static unsigned pci_writes;
static unsigned changed,domain,emmc_writes;
static uint32_t emmc[0x814/4],scmi[64],random_regs[128];
static unsigned random_reads,random_writes,random_data,random_route,random_stuck;
static uint32_t i2c6[0x220/4],ioc0[0x801c/4],gpio0[6];
static uint64_t now,hz=1000;
static uint64_t arm_ms(void){return now;}
static uint64_t arm_ticks(void){return now;}
static void arm_display_changed(void){changed++;}
static uint32_t usb2_grf[2][4],ehci_cap[2][64],ohci_regs[2][64];
static unsigned usb2_access,companion_writes;
static uint32_t *mock_reg(uintptr_t addr){
    for(unsigned i=0;i<2;i++){
        uintptr_t offset=addr-(0xfc800000+i*0x80000);
        if(offset<256){usb2_access|=1u<<i;return &ehci_cap[i][offset/4];}
        if(offset-0x40000<256){usb2_access|=1u<<i;return &ohci_regs[i][(offset-0x40000)/4];}
        offset=addr-(0xfd5d8000+i*0x4000);
        if(offset<16)return &usb2_grf[i][offset/4];
    }
    assert(!(addr&3));
    if(addr-0xfec10000<sizeof analog){
        assert(!(cru[0x82c/4]&0x4000)&&!(cru[0xa2c/4]&0x4000));
        adc_access++;
        return analog+(addr-0xfec10000)/4;
    }
    if(addr-0xfec90000<sizeof i2c7){
        assert(!(cru[0x828/4]&16384)&&!(cru[0x82c/4]&64));
        return i2c7+(addr-0xfec90000)/4;
    }
    for(unsigned i=0;i<2;i++){
        unsigned off=addr-(0xfddf0000+0x4000*i);
        if(off<sizeof sai_out[i]){
            assert(!(cru[0x8f8/4+i]&(i?8:4096)));
            return sai_out[i]+off/4;
        }
    }
    if(addr-0xfddf8000<sizeof sai7){
        assert(!(cru[0x8f0/4]&1)&&(pmu[0x290/4]&(1<<18)));
        return sai7+(addr-0xfddf8000)/4;
    }
    if(addr-0xfed10000<sizeof dma2){
        assert(!(cru[0x828/4]&128));
        return dma2+(addr-0xfed10000)/4;
    }
    if(addr-0xfe470000<sizeof sai){
        assert(!(cru[0x81c/4]&17)&&(pmu[0x290/4]&(1<<19)));
        return sai+(addr-0xfe470000)/4;
    }
    if(addr-0xfea10000<sizeof dma0){
        assert(!(cru[0x828/4]&32));
        return dma0+(addr-0xfea10000)/4;
    }
    if(addr-0xfec80000<sizeof i2c6){
        assert(!(cru[0x828/4]&8192)&&!(cru[0x82c/4]&32));
        return i2c6+(addr-0xfec80000)/4;
    }
    if(addr-0xfd8a0000<sizeof gpio0)return gpio0+(addr-0xfd8a0000)/4;
    if(addr-0xfd5f0000<sizeof ioc0)return ioc0+(addr-0xfd5f0000)/4;
    if(addr-0x10f000<sizeof scmi)return scmi+(addr-0x10f000)/4;
    if(addr-0xfe2e0000<sizeof emmc)return emmc+(addr-0xfe2e0000)/4;
    if(addr==0xfd5f8074)return ddc_mux;
    if(addr-0xfd5f808c<8)return ddc_mux+1+(addr-0xfd5f808c)/4;
    if(addr==0xfd5a4008)return &vop_grf;
    if(addr==0xfd5a8000)return tx_vo;
    if(addr-0xfd5a800c<28)return tx_vo+(addr-0xfd5a8000)/4;
    for(unsigned i=0;i<2;i++){
        uintptr_t cfg=addr-(0xfd5e0000+i*0x4000),phy=addr-(0xfed60000+i*0x10000);
        if(cfg<sizeof phygrf[i])return phygrf[i]+cfg/4;
        if(phy<sizeof txphy[i]){
            assert(!(cru[0x920/4]&(32u<<i)));
            return txphy[i]+phy/4;
        }
        uintptr_t offset=addr-(0xfde80000+i*0x20000);
        if(offset<sizeof tx[i]){
            assert(!(cru[0x8f4/4]&(i?0x84:1))&&(i||!(cru[0x8f0/4]&0x800)));
            tx_access++;
            return tx[i]+offset/4;
        }
    }
    if(addr-0xfdee0000<sizeof input)return input+(addr-0xfdee0000)/4;
    if(addr-0xfd5f8078<8)return mux_d+(addr-0xfd5f8078)/4;
    if(addr==0xfd5a8008)return &vo_grf;
    if(addr-0xfec00000<sizeof ts){
        assert(!(cru[0x830/4]&1)&&!(cru[0xa30/4]&3));
        return ts+(addr-0xfec00000)/4;
    }
    if(addr-0xfd8b0030<sizeof pwm){
        assert(!(pmuclk[0x804/4]&0x3000));
        return pwm+(addr-0xfd8b0030)/4;
    }
    if(addr-0xfd7f0000<sizeof pmuclk)return pmuclk+(addr-0xfd7f0000)/4;
    if(addr==0xfd5f8068)return &mux3;
    if(addr==0xfd5fa134)return &pull3;
    if(addr-0xfec40000<sizeof gpio3){assert(!(cru[0x844/4]&4));return gpio3+(addr-0xfec40000)/4;}
    if(addr-0xfec50000<sizeof gpio4){assert(!(cru[0x844/4]&16));return gpio4+(addr-0xfec50000)/4;}
    if(addr-0xfd5f0000<sizeof pads)return pads+(addr-0xfd5f0000)/4;
    uintptr_t db=0xa40000000ULL+domain*0x400000;
    uintptr_t rp=0xfe150000+domain*0x10000,cf=0xf0000000+domain*0x1000000;
    if(addr-db<sizeof dbi)return dbi+(addr-db)/4;
    if(addr-(db+0x300000)<sizeof atu)return atu+(addr-(db+0x300000))/4;
    if(addr-rp<sizeof pcie)return pcie+(addr-rp)/4;
    if(addr-0xfc900000<sizeof smmu)return smmu+(addr-0xfc900000)/4;
    if(addr-atu[2]<sizeof endpoint_regs&&atu[2]){
        assert((dbi[1]&6)==6&&(config[1]&2)&&atu[1]==0x80000000);
        return endpoint_regs+(addr-atu[2])/4;
    }
    if(addr-cf<sizeof config){
        assert(atu[128]==4&&atu[129]==0x80000000&&atu[130]==cf&&atu[133]==((dbi[6]>>8)<<24));
        return config+(addr-cf)/4;
    }
    if(addr-0xfd8d8000<sizeof pmu)return pmu+(addr-0xfd8d8000)/4;
    if(addr-0xfd7c0000<sizeof cru)return cru+(addr-0xfd7c0000)/4;
    if(addr-0xfdd90000<sizeof display_regs)return display_regs+(addr-0xfdd90000)/4;
    if(addr-0xfd58c000<sizeof grf)return grf+(addr-0xfd58c000)/4;
    assert(addr-0xfec20000<sizeof gpio);
    return gpio+(addr-0xfec20000)/4;
}
static void write32(uintptr_t addr,uint32_t value){
    if(addr-0xfe378000<sizeof random_regs){
        unsigned r=(addr-0xfe378000)/4;
        assert(random_route&&(r==0||r==2||r==4||r==5||r==24));
        random_writes++;
        if(r==5){if(!random_stuck)random_regs[r]&=~value;}
        else random_regs[r]=value;
        return;
    }
    if(addr==0xfb080000||addr==0xfb090000){
        assert(value==1&&mc[0x700/4]==2&&mc[0x704/4]==1&&mc_route==7);
        mc_bells++;return;
    }
    if(addr-0xfb000000<sizeof mc){
        unsigned off=addr-0xfb000000;
        unsigned reg=off>=0x2440?off-64:off;
        assert(off==0x304||off==0x28||off==0x24||off==0x1a0||off==0x1e0||off==0x30||
               off==0x700||off==0x1004||off==0x1008||off==0x2004||off==0x2008||(reg>=0x2400&&reg<=0x240c)||
               reg==0x2430||reg==0x2434||reg==0x2418);
        mc_writes++;
        if(off==mc_drop)return;
        if(reg==0x2418){
            assert(value==1&&mc[0x2008/4]==(off==reg?0x10001:0x20003)&&(mc_route&3)==3);
            assert(!mc[(off+16)/4]&&!mc[0x2000/4]);
            mc_updates++;
            mc[(off+16)/4]=1;
        }
        if(off==0x24)mc[8]&=~value;
        else if(off==0x1004)mc[0x1000/4]&=~value;
        else if(off==0x2004)mc[0x2000/4]&=~value;
        else mc[off/4]=value;
        return;
    }
    uint32_t *r=mock_reg(addr),mask=value>>16;
    if(addr==drop_pad)return;
    if(addr-0xfec10000<sizeof analog){
        unsigned off=addr-0xfec10000;
        assert(!(cru[0x82c/4]&0xc000)&&adc_route);
        adc_writes++;
        if(off==0x114||off==0x118){*r&=~value;return;}
        if(off==0){
            assert(value==0x3ff0050&&analog[0x160/4]);
            *r=64;analog[0x10c/4]=1;return;
        }
        if(off!=0x98&&off!=0x9c&&off!=0x160){
            assert(off==4||off==12||off==0x94||off==0x14||off==0x18||off==0x54||off==0x58);
            *r=value;return;
        }
    }
    if(addr>=0xfddf0000&&addr<0xfddf8000){
        if((addr&0xff)==0x14){r[1]&=~((value&0x40004)>>1);value&=~0x40004u;}
        *r=value;return;
    }
    if(addr==0xfd7c0534||addr==0xfd7c0544||addr==0xfd7c052c||addr==0xfd7c0364||addr==0xfd7c036c){*r=value;return;}
    if(addr-0xfec90000<sizeof i2c7){
        if(addr==0xfec9001c)*r&=~value;else *r=value;
        return;
    }
    if(addr-0xfddf8000<sizeof sai7){
        if(addr==0xfddf8014){sai7[6]&=~((value&0x40004)>>1);value&=~0x40004u;}
        *r=value;return;
    }
    if(addr-0xfed10000<sizeof dma2){
        if(addr==0xfed1002c)dma2[9]=dma2[10]=0;
        if(addr==0xfed10d04){
            if(dma2[0xd08/4]==0xa20000){assert(digital_routes==7);dma2[64]=7;}
            else {assert(dma2[0xd08/4]==0x10001);dma2[64]=0;}
        }
        *r=value;return;
    }
    if(addr-0xfe470000<sizeof sai){
        if(addr==0xfe470014){sai[6]&=~((value&0x40004)>>1);value&=~0x40004u;}
        if(addr==0xfe470020&&(value&2))sai[11]=0;
        if(addr==0xfe470020&&(value&1))sai[3]=0;
        *r=value;return;
    }
    if(addr-0xfea10000<sizeof dma0){
        if(addr==0xfea1002c)dma0[9]=dma0[10]=0;
        if(addr==0xfea10d04){
            if(dma0[0xd08/4]==0xa20000){assert(audio_routes==15);dma0[64]=7;}
            else {assert(dma0[0xd08/4]==0x10001);dma0[64]=0;}
        }
        *r=value;return;
    }
    if(addr==0xfec20064){gpio[0x50/4]&=~((mask&value)<<16);return;}
    if(addr==0xfec50060){gpio4[0x50/4]&=~(mask&value);return;}
    if(addr==0xfd5a4008&&drop_pin)return;
    if(addr==0xfd7c04c0){
        if(mask&0x180)assert(cru[0x8d0/4]&0x2000);
        if(mask&0x600)assert(cru[0x8d4/4]&1);
    }
    if(addr-0xfed60000<0x20000){
        unsigned i=addr>=0xfed70000;
        assert(value<256&&!(cru[0xb20/4]&(32u<<i)));
        *r=value;
        return;
    }
    if(addr>=0xfde80000&&addr<0xfdec0000){
        unsigned off=addr&0x1ffff;
        assert(off==0x40||off==0x820||off==0x82c||off==0xaa8||(off>=0xc20&&off<=0xc2c)||
               off==0xe20||off==0xe40||off==0xe44||off==0xe60||off==0xe64||off==0x44||off==0x968||off==0x80||off==0xe4||off==0xec||off==0xf4||off==0xf8||off==0x3024||off==0x3028);
        if(off==0x3028)r[-2]&=~value;
        else *r=value;
        return;
    }
    if(addr==0xfc800060||addr==0xfc880060){
        assert(!value);
        companion_writes++;
        *r=value;
        return;
    }
    if(addr-0xfec80000<sizeof i2c6){
        assert(addr<=0xfec8001c&&addr!=0xfec80010); // no outgoing payload
        if(addr==0xfec8001c)*r&=~value;
        else *r=value;
        return;
    }
    if(addr-0x10f000<sizeof scmi){*r=value;return;}
    if(addr-0xfe2e0000<sizeof emmc){*r=value;emmc_writes++;return;}
    if(addr-0xfdee0000<sizeof input){
        input_writes++;
        unsigned off=addr-0xfdee0000;
        if(off==0x5018||off==0x5038){r[-2]&=~value;return;}
        if(off==0x4410){input[0x4430/4]&=~value;return;}
        if(off==0x4428&&(value&128))edid_bytes=0;
        if(off==0x4424){
            assert(input[0x4428/4]==0xd0&&edid_bytes<sizeof edid);
            edid[edid_bytes++]=value;
        }
        if(off==0xf0){
            assert(input[0x5034/4]==1024&&value==2);
            phy_writes++;
        }
        *r=value;return;
    }
    if(addr-0xfec00000<sizeof ts){
        sensor_writes++;
        if(addr==0xfec00024){*r&=~value;return;}
        if(addr>=0xfec0006c){*r=value;return;}
    }
    if(addr-0xfd8b0030<sizeof pwm){
        if(addr!=0xfd8b003c)assert(pwm[3]&64);
        *r=value;
        pwm_writes++;
        return;
    }
    uintptr_t db=0xa40000000ULL+domain*0x400000,cf=0xf0000000+domain*0x1000000;
    if(addr==dropped&&*r!=value){dropped=0;return;}
    if(addr-db-0x300000<sizeof atu){*r=value;return;}
    if(addr==db+4||addr==cf+4){
        assert(!(value>>16));
        *r=(*r&0xffff0000)|value;
        if(addr==cf+4)pci_writes++;
        return;
    }
    if(addr==db+24||addr==db+32){*r=value;return;}
    if(addr-cf-16<24){
        assert(!(config[1]&7));
        unsigned i=(addr-cf-16)/4;
        *r=(*r&~bar_mask[i])|(value&bar_mask[i]);
        pci_writes++;
        return;
    }
    if(addr-0xfdd90000<sizeof display_regs){
        assert(addr<0xfdd92000&&video_writes<96);
        unsigned off=addr-0xfdd90000;
        if(off==0xa0||off==0xb0){assert(mask==32);*r=value&32;return;}
        if(off==0xa4||off==0xb4){assert(value==0x200020);r[1]&=~32u;return;}
        *r=value;
        video_writes++;
        return;
    }
    assert(mask&&!(value&~mask&0xffff));
    *r=(*r&~mask)|(value&mask);
}
static void device(const char *name,uintptr_t base,unsigned cls,unsigned irq,const char *driver){
    if(cls==0x0c0330)assert(base==0xfc400000||base==0xfc000000||base==0xfcd00000);
    assert(arm_count<ARM_DEVICES);
    arm_device[arm_count].base=base;
    arm_device[arm_count].driver=driver;
    arm_device[arm_count].name=name;
    arm_device[arm_count++].irq=irq;
}
volatile uint64_t usb_irqs;
volatile uint32_t usb_notices[3];
static int route_fail,ir_route,sense_routes;
static int gic_route(unsigned id,int on){if(route_fail)return 0;
    if(id==430){adc_route=on;return 1;}
    if(id==310){sense_routes+=on?1:-1;return 1;}
    if(id==122||id==123||(id>=217&&id<=219)){
        unsigned bit=id>=217?4:1u<<(id-122);
        if(on)digital_routes|=bit;else digital_routes&=~bit;
        return 1;
    }
    if(id==118||id==119||id==212||id==356){
        unsigned bit=id==356?8:id==212?4:1u<<(id-118);
        if(on)audio_routes|=bit;else audio_routes&=~bit;
        return 1;
    }
    if(id==313){ir_route=on;return 1;}if(id==432){random_route=on;return 1;}if(id>=124&&id<=126){
    if(mc_fail==id)return 0;
    if(on)mc_route|=1u<<(126-id);
    else gic_mask(id);
    return 1;
}return id==188||id==204||id==208||id==355||id==235||id==237||id==210||id==211||(id==429&&!no_alarm)||id==252||id==253||id==392||id==393;}
static uint32_t usb_grf[2][49],usb_regs[3][0xa00/4];
static unsigned usb_reads[2];
static unsigned read32(uintptr_t addr){
    if(addr-0xfe378000<sizeof random_regs){
        unsigned r=(addr-0xfe378000)/4;
        random_reads++;
        if(r>=8&&r<16){
            assert(!random_regs[4]&&random_regs[5]==1);
            random_data++;
        }
        return random_regs[r];
    }
    if(addr-0xfb000000<sizeof mc){
        assert((pmu[0x290/4]&2)&&!(cru[0x908/4]&0x7fda)&&!(cru[0xb08/4]&0x5f30));
        mc_reads++;
        if(mc_carry&&addr==0xfb000090){
            mc_carry=0;mc[0x94/4]++;mc[0x90/4]=7;
            return UINT32_MAX;
        }
        if(addr==0xfb00100c)return mc[0x1000/4]&mc[0x1008/4];
        if(addr==0xfb00200c)return mc[0x2000/4]&mc[0x2008/4];
        return addr==0xfb00002c?(mc[8]&mc[10]):mc[(addr-0xfb000000)/4];
    }
    for(unsigned i=0;i<2;i++){
        uintptr_t off=addr-(0xfc00c000+i*0x400000);
        if(off<sizeof usb_regs[i]){usb_reads[i]++;return usb_regs[i][off/4];}
        off=addr-(0xfd5d0000+i*0x4000);
        if(off<sizeof usb_grf[i])return usb_grf[i][off/4];
    }
    if(addr-0xfcd0c000<sizeof usb_regs[2])return usb_regs[2][(addr-0xfcd0c000)/4];
    if(addr-0xfdee0000<sizeof input)input_reads++;
    if(addr-0xfec00000<sizeof ts)sensor_reads++;
    if(addr-0xfdd90000<sizeof display_regs){
        assert(!(cru[0x8d0/4]&0x305));
        if(addr>=0xfdd91800&&addr<0xfdd92000)assert(!(display_regs[0x34/4]&128));
        video_reads++;
    }
    return *mock_reg(addr);
}
#include "drivers/board/rk3588.h"
enum { IO_PAGES=(ARM_DMA_END-ARM_DMA_BASE)/4096 };
static void *arm_dma_pages(uint32_t,unsigned);
static void arm_dma_free(void *);
#include "drivers/gpu/rk3588_mali.h"
static struct {int routed;} rga;
#include "services/reports/mali.h"
#include "services/reports/commands.h"
#include "drivers/usb/dwc3/discover.h"
Usb2Bus ehci_bus[USB2_BUSES];
unsigned ehci_count;
Usb2Bus ohci_bus[USB2_BUSES];
unsigned ohci_count;
#include "drivers/usb/host/rk3588_usb2.h"
#include "usb_test.h"
#include "drivers/gpu/rk3588_hdmi.h"
#include "drivers/board/rk3588_thermal.h"
#include "thermal_test.h"
#include "drivers/board/rk3588_saradc.h"
#include "core/cpu/arm64.h"
ArmCpuInfo arm_cpu[ARM_CPUS];
static int arm_smccc(unsigned,uint64_t,uint64_t,uint32_t *);
#include "drivers/board/rk3588_cpu.h"
#include "services/reports/rk3588_sensors.h"
#include "adc_test.h"
#include "ir_test.h"
static void check_capture(void);
static void check_hdmi_audio(void *dt);
static void check_playback(const void *dt);
#include "rx_test.h"
#include "ddc_test.h"
static void check_hdmi(void *dt){
    int gpu=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-mali");
    assert(named_spi(dt,gpu,"gpu")==126&&!named_spi(dt,gpu,"hpd"));
    unsigned first=arm_count;
    hdmi_discover(dt);
    assert(arm_count==first+2&&!hdmi[2].regs);
    rx_attach(dt);
    assert(!rx.base&&!input_reads&&!input_writes);
    arm_count=first;
    // The older U-Boot tree disables RX. Exercise the newer board wiring too.
    int rx=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-hdmirx-ctrler");
    assert(rx>=0&&!fdt_setprop_string(dt,rx,"status","okay"));
    int bank=fdt_path_offset(dt,"gpio1");
    assert(bank>=0);
    fdt32_t pins[]={cpu_to_fdt32(fdt_get_phandle(dt,bank)),cpu_to_fdt32(22),cpu_to_fdt32(1)};
    assert(!fdt_setprop(dt,rx,"hpd-gpios",pins,sizeof pins));
    hdmi_discover(dt);
    assert(arm_count==first+3&&hdmi[0].irq==392&&hdmi[1].irq==393&&hdmi[2].irq==310);
    assert(arm_device[hdmi[2].index].irq==211);
    grf[0x384/4]=1<<16;
    gpio[0x78/4]=0x0101157c;
    gpio[0x70/4]=1<<22;
    gpio[0x10/4]=1;
    cru[0x840/4]=0x4000;
    gpio[2]=1u<<5;
    pads[0x8024/4]=0xa00f;pads[0x9110/4]=0xffff;
    grf[0x308/4]=0x8000;
    route_fail=1;hdmi_start();route_fail=0;
    assert(grf[0x308/4]==0x8000&&pads[0x8024/4]==0xa00f);
    hdmi_start();
    assert(!(grf[0x308/4]&0x2000));
    assert(cru[0x840/4]==0x4000&&!arm_device[hdmi[0].index].driver);
    assert(pads[0x8024/4]==0xa50f&&pads[0x9110/4]==0xcfff);
    assert(!(grf[0x31c/4]&4096)&&(grf[0x31c/4]&8192));
    assert(!arm_device[hdmi[2].index].driver&&!gpio[0x14/4]);
    gpio[0x10/4]=gpio[2]=0;
    hdmi_start();
    assert(!cru[0x840/4]&&pads[0x8024/4]==0xa55f&&pads[0x9110/4]==0xc3ff);
    assert(arm_device[hdmi[2].index].irq==310&&gpio[0x14/4]==64&&gpio[0x34/4]==64);
    assert(strstr(arm_device[hdmi[0].index].name,"present"));
    assert(strstr(arm_device[hdmi[1].index].name,"absent"));
    assert(strstr(arm_device[hdmi[2].index].name,"no 5V"));
    gpio[0x50/4]=1<<22;
    assert(!hdmi_irq(211)&&hdmi_irq(392)&&hdmi_irq(393)&&rk_sense_irq(310)&&!gpio[0x50/4]);
    assert(hdmi_due==50&&(grf[0x308/4]&0xa000)==0xa000&&gpio[0x1c/4]==64);
    grf[0x384/4]=1<<24;
    gpio[0x70/4]=0;
    now=49;hdmi_dispatch();rk_sense_step();assert(!changed);
    now=50;hdmi_dispatch();rk_sense_step();
    assert(changed==2&&!hdmi_due&&!sense_due&&!(grf[0x308/4]&0xa000)&&!gpio[0x1c/4]);
    assert(strstr(arm_device[hdmi[0].index].name,"absent"));
    assert(strstr(arm_device[hdmi[1].index].name,"present"));
    assert(strstr(arm_device[hdmi[2].index].name,"(5V)"));
    check_rx(dt);
    // Invalid pin metadata must not grant permission to change a GPIO.
    int tx=fdt_path_offset(dt,"/hdmi@fde80000");
    const fdt32_t *ph=dt_cells(dt,tx,"pinctrl-0",4);
    assert(ph&&rk_pins_declared(dt,tx,ddc_pins));
    int scl=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(ph[2]));
    const fdt32_t *entry=dt_cells(dt,scl,"rockchip,pins",4);
    int cfg=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(entry[3]));
    assert(prop(dt,cfg,"drive-strength")==5);
    assert(!fdt_setprop_inplace_u32(dt,cfg,"drive-strength",7));
    assert(!rk_pins_declared(dt,tx,ddc_pins)&&rk_pins_declared(dt,tx,hpd_pins));
    assert(!fdt_setprop_inplace_u32(dt,cfg,"drive-strength",5));
    check_ddc();
    assert(!fdt_setprop_u32(dt,rx,"interrupts",0)&&!named_spi(dt,rx,"dma"));
    puts("PASS named IRQs, both HDMI output levels, input 5V and GPIO bank ownership");
}

#include "power_test.h"
#include "vop_test.h"
static void *arm_dma_pages(uint32_t key,unsigned pages){return dma_pages(key,pages);}
static void arm_dma_free(void *p){assert(pages_put((uintptr_t)p));}
static Display test_planes[2];
static uint8_t model_font[5001];
unsigned arm_mali_font(const uint8_t **data){
    for(unsigned i=0;i<sizeof model_font;i++)model_font[i]=i;
    *data=model_font;
    return sizeof model_font;
}
unsigned arm_mali_views(Display *views,unsigned key){
    unsigned mask=0;
    for(unsigned i=0;i<2;i++)if(test_planes[i].pixels){
        views[i]=test_planes[i];mask|=1u<<i;
    }
    return mask;
}
#include "mali_test.h"
#include "capture_test.h"
#include "drivers/storage/sd/platform.h"
static unsigned host_irqs;
void card_interrupt(void){assert(card.base==0xfe2e0000||card.base==0xfe2c0000);host_irqs++;}
static void arm_log(const char *line){(void)line;}
#include "rtc_test.h"
static void check_gpio(const void *dt);
#include "audio_test.h"
#include "gpio_test.h"
#include "hdmi_audio_test.h"
static unsigned scmi_calls,scmi_fault;
static int arm_smccc(unsigned fn,uint64_t a,uint64_t b,uint32_t *word){
    if(fn==0x84000050)return -1;
    assert(fn==0x82000010&&!a&&!b&&!word&&!(scmi[1]|scmi[4]));
    unsigned id=scmi[7],op=scmi[6]&0x3ffff;
    assert(scmi[5]==8);
    if(op==0x5006){
        static const unsigned rates[]={1416000000,0,2016000000,2208000000};
        assert(id==0||id==2||id==3);
        scmi[5]=scmi_fault==2?12:scmi_fault==6?20:16;
        scmi[8]=scmi_fault==7?0:rates[id];
        scmi[9]=scmi_fault==8;
    }else{
        assert(op==0x5003&&(id==23||id==9||id==12));
        scmi[5]=scmi_fault==2?8:28;
        scmi[8]=scmi_fault!=id;
    }
    scmi_calls++;
    scmi[1]=scmi_fault==1?3:1;
    if(scmi_fault==3)scmi[6]^=1u<<18;
    scmi[7]=scmi_fault==4?-1:0;
    return scmi_fault==5?-1:0;
}
#include "drivers/storage/sd/arm.h"
#include "drivers/storage/sd/rk3588.h"
#include "drivers/board/entropy_smccc.h"
#include "drivers/board/entropy_rk3588.h"
#include "rng_test.h"
#include "clock_test.h"
static void check_sd(const void *dt){
    unsigned count=arm_count;
    hw.psci=1;
    card=(CardHost){0};
    scmi_calls=0;
    pmu[0x290/4]=0;
    rk_sd(dt,CARD_SDHC);
    assert(!card.base&&arm_count==count+1&&!scmi_calls);
    arm_count=count;
    pmu[0x290/4]=1u<<26;
    rk_sd(dt,CARD_EMMC);
    assert(!card.base&&arm_count==count+1&&!scmi_calls);
    arm_count=count;
    scmi[1]=0;
    rk_sd(dt,CARD_SDHC);
    assert(!card.base&&!scmi_calls);
    unsigned errors[]={1,2,3,4,5,9,23};
    for(unsigned i=0;i<sizeof errors/sizeof *errors;i++){
        scmi[1]=1;scmi_fault=errors[i];arm_count=count;
        rk_sd(dt,CARD_SDHC);
        assert(!card.base&&arm_count==count+1);
    }
    scmi[1]=1;scmi_fault=scmi_calls=0;arm_count=count;
    rk_sd(dt,CARD_SDHC);
    assert(scmi_calls==2&&card.base==0xfe2c0000&&card.kind==CARD_SDHC);
    pmu[0x290/4]|=1u<<23;
    rk_card(dt,CARD_SDHC);
    assert(arm_count==count+2&&card.slot==count&&card.kind==CARD_SDHC);
    assert(card_route()&&card_irq(235)&&!card_irq(237));
    arm_count=count;
    puts("PASS SD host selection, PMU, SCMI clocks, failed or stale responses and GIC routing");
}
static void check_emmc(const void *dt){
    unsigned count=arm_count;
    emmc_writes=host_irqs=0;
    pmu[0x290/4]=1u<<23;
    struct {uint32_t *reg,mask;} denied[]={
        {pmu+0x290/4,1u<<23},{pmu+0x180/4,1u<<24},{pmu+0x120/4,1u<<18},
        {cru+0x800/4+31,1u<<4},{cru+0xa00/4+31,1u<<6}
    };
    card=(CardHost){0};
    for(unsigned i=0;i<sizeof denied/sizeof *denied;i++){
        *denied[i].reg^=denied[i].mask;
        rk_card(dt,CARD_EMMC);
        assert(!card.base&&arm_count==count+1&&!card_route()&&!emmc_writes);
        *denied[i].reg^=denied[i].mask;
        arm_count=count;
    }
    rk_card(dt,CARD_EMMC);
    assert(card.kind==CARD_EMMC&&card.base==0xfe2e0000&&card.slot==count&&!emmc_writes);
    rk_sd(dt,CARD_EMMC);
    assert(arm_count==count+2&&card.slot==count&&card.kind==CARD_EMMC);
    route_fail=1;assert(!card_route());route_fail=0;
    assert(card_route()&&!card_irq(236)&&card_irq(237)&&host_irqs==1);
    cru[0x300/4+77]=0x3f42;
    assert(card.prepare(card.base)==24&&cru[0x300/4+77]==0x8042);
    assert(emmc_writes==6&&emmc[0x800/4]==0x1000001&&(emmc[0x52c/4]&1));
    arm_count=count;
    puts("PASS eMMC discovery, NVM domains, gated host, reset, IRQ and DLL bypass");
}
#include "drivers/storage/nvme/platform.h"
#include "drivers/pci/rk3588.h"
#include "pci_test.h"

int main(int argc,char **argv){
    static unsigned char dt[512*1024] __attribute__((aligned(8)));
    assert(argc==2||argc==3);
    FILE *file=fopen(argv[1],"rb");
    assert(file);
    size_t bytes=fread(dt,1,sizeof dt,file);fclose(file);
    assert(bytes>=40&&bytes==fdt_totalsize(dt));
    assert(!fdt_open_into(dt,dt,sizeof dt));
    int ram=fdt_add_subnode(dt,0,"memory@0");
    assert(ram>=0&&!fdt_setprop_string(dt,ram,"device_type","memory"));
    fdt64_t r[]={0,cpu_to_fdt64(0xf0000000)};
    assert(!fdt_setprop(dt,ram,"reg",r,sizeof r));
    RkBoard b={0};
    r[0]=cpu_to_fdt64(0x40000000);
    assert(!fdt_setprop(dt,ram,"reg",r,sizeof r)&&!rk_discover(dt,&b));
    r[0]=0;
    assert(!fdt_setprop(dt,ram,"reg",r,sizeof r));
    assert(rk_discover(dt,&b));
    assert(b.gic==0xfe600000&&b.redist==0xfe680000&&b.redist_size>=8*0x20000);
    assert(b.uart==0xfeb50000&&b.uart_irq==365&&b.psci==1&&b.cpus==254);
    assert(pages_add(0x100000,1)&&pages_add_dma((uintptr_t)scanout,sizeof scanout/4096));
    check_hosts(dt);
    check_mali(dt);
    int tx0=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-dw-hdmi-qp");
    assert(rk_domain(dt,tx0,RK_VO1)&&!rk_domain(dt,tx0,RK_VDPU));
    unsigned owner=rk.power_id;
    rk.power_id=rk.clock_id;
    assert(!rk_domain(dt,tx0,RK_VO1));
    rk.power_id=owner;
    assert(!rk_powered(0));
    check_clocks(dt);check_adc(dt);
    check_audio(dt);
    check_ir(dt);
    check_hdmi(dt);
    check_power(dt);
    check_vop(dt);
    check_wake(dt);
    check_pcie(dt);
    check_emmc(dt);
    check_sd(dt);
    check_rng(dt);
    check_thermal(dt);
    check_rtc(dt);
    assert(!simplefb(dt).pixels);
    int chosen=fdt_path_offset(dt,"/chosen");
    char tag[16];
    assert(!fdt_setprop_string(dt,chosen,"bootargs","native.workspace=nvme-0123456789abcdef"));
    assert(tree_workspace(dt,tag)==ARM_NVME&&!memcmp(tag,"0123456789abcdef",16));
    assert(!fdt_setprop_string(dt,chosen,"bootargs","native.workspace=nvme-0123456789abcdef native.workspace=sd"));
    assert(!tree_workspace(dt,tag));
    assert(!fdt_setprop_string(dt,chosen,"bootargs","native.workspace=sd-0123456789abcdef"));
    assert(tree_workspace(dt,tag)==CARD_SDHC&&!memcmp(tag,"0123456789abcdef",16));
    assert(!fdt_setprop_string(dt,chosen,"bootargs","native.workspace=sd-0123456789abcdef native.workspace=sd"));
    assert(!tree_workspace(dt,tag));
    assert(!fdt_setprop_string(dt,chosen,"bootargs","native.workspace=emmc-0123456789abcdef"));
    assert(tree_workspace(dt,tag)==CARD_EMMC&&!memcmp(tag,"0123456789abcdef",16));
    assert(!fdt_setprop_string(dt,chosen,"bootargs","native.workspace=emmc-0123456789abcdeg"));
    assert(!tree_workspace(dt,tag));
    int fb=fdt_add_subnode(dt,chosen,"framebuffer@a000000");
    assert(fb>=0&&!fdt_setprop_string(dt,fb,"compatible","simple-framebuffer"));
    assert(!fdt_setprop_string(dt,fb,"format","x8r8g8b8"));
    assert(!fdt_setprop_u32(dt,fb,"width",1280)&&!fdt_setprop_u32(dt,fb,"height",720));
    assert(!fdt_setprop_u32(dt,fb,"stride",5120));
    fdt64_t screen_range[]={cpu_to_fdt64(0x0a000000),cpu_to_fdt64(5120*720)};
    assert(!fdt_setprop(dt,fb,"reg",screen_range,sizeof screen_range));
    assert(simplefb(dt).width==1280&&simplefb(dt).pitch==1280);
    screen_range[0]=cpu_to_fdt64(ARM_DMA_BASE);
    assert(!fdt_setprop(dt,fb,"reg",screen_range,sizeof screen_range)&&!simplefb(dt).pixels);
    int reserved=fdt_path_offset(dt,"/reserved-memory");
    assert(reserved>=0);
    int buffer=fdt_add_subnode(dt,reserved,"framebuffer@b000000");
    assert(buffer>=0&&!fdt_setprop_u32(dt,buffer,"phandle",0x12345));
    screen_range[0]=cpu_to_fdt64(0xb000000);
    assert(!fdt_setprop(dt,buffer,"reg",screen_range,sizeof screen_range));
    fb=fdt_path_offset(dt,"/chosen/framebuffer@a000000");
    assert(!fdt_setprop_u32(dt,fb,"memory-region",0x12345));
    assert((uintptr_t)simplefb(dt).pixels==0xb000000);
    assert(!fdt_setprop_u32(dt,fb,"memory-region",0x12346));
    screen_range[0]=cpu_to_fdt64(0xa000000);
    assert(!fdt_setprop(dt,fb,"reg",screen_range,sizeof screen_range)&&!simplefb(dt).pixels);
    assert(!fdt_setprop_u32(dt,fb,"memory-region",0x12345));
    int peer=fdt_add_subnode(dt,fdt_path_offset(dt,"/chosen"),"framebuffer@a100000");
    assert(peer>=0&&!fdt_setprop_string(dt,peer,"compatible","simple-framebuffer"));
    assert(!fdt_setprop_string(dt,peer,"format","x8r8g8b8"));
    assert(!fdt_setprop_u32(dt,peer,"width",1280)&&!fdt_setprop_u32(dt,peer,"height",720));
    assert(!fdt_setprop_u32(dt,peer,"stride",5120));
    Display extra;
    for(unsigned i=0;i<3;i++){
        screen_range[0]=cpu_to_fdt64(0xb000000+(i==2?0x500000:i*4096));
        assert(!fdt_setprop(dt,peer,"reg",screen_range,sizeof screen_range));
        Display one=simplefb_pair(dt,&extra);
        assert(one.pixels&&!!extra.pixels==(i==2));
    }
    assert(!fdt_setprop_string(dt,peer,"format","x8b8g8r8"));
    assert(simplefb_pair(dt,&extra).pixels&&!extra.pixels);
    puts("PASS firmware framebuffer address, aliases, channel order, DMA exclusion and memory-region precedence");
    assert(!fdt_setprop_string(dt,0,"compatible","rockchip,rk3588"));
    assert(!rk_discover(dt,&b));
    puts("PASS RK3588 board, GIC, UART, PSCI, eight CPU affinities and board mismatch");
    if(argc==3){
        file=fopen(argv[2],"rb");assert(file);
        bytes=fread(dt,1,sizeof dt,file);fclose(file);
        assert(bytes==fdt_totalsize(dt));
        memset(&vop,0,sizeof vop);
        memset(hdmi,0,sizeof hdmi);
        memset(ddc,0,sizeof ddc);
        memset(&rx,0,sizeof rx);
        memset(gpio,0,sizeof gpio);
        memset(edges,0,sizeof edges);rx_sense=(RkSense){0};senses=NULL;sense_routes=0;
        arm_count=0;gpio[0x78/4]=0x0101157c;
        check_hosts(dt);
        check_mali(dt);
        check_rtc(dt);
        check_rng(dt);
        check_clocks(dt);check_adc(dt);
        check_audio(dt);
        check_ir(dt);
        hdmi_discover(dt);hdmi_start();rx_attach(dt);
        assert(rx.base==0xfdee0000&&rx.phase==RX_OFF);
        check_power(dt);
        check_input_pins();
        power_input();
        check_ddc();
        vop_discover(dt);
        check_wake(dt);
        puts("PASS enabled receiver binds from the shared ISO board tree");
    }
}
