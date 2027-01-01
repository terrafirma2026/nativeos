#include <stdio.h>
#include <assert.h>
#include "tree.h"
#include "../../drivers/board/rtc_ds1338.h"
int main(int argc,char **argv){
    assert(argc==2);
    static unsigned char blob[256*1024] __attribute__((aligned(8)));
    PiDevices d={0};
    FILE *f=fopen(argv[1],"rb");assert(f);
    size_t n=fread(blob,1,sizeof blob,f);fclose(f);
    assert(n>=40&&n==fdt_totalsize(blob));
    assert(pi_discover(blob,&d)&&d.cpu_mask==15);
    assert(d.gpio==0xfe200000&&d.act_pin==42&&!d.act_low&&d.rng==0xfe104000);
    assert(!d.spi&&!d.i2c);
    assert(rtc_seconds((uint8_t[]){0x59,0x59,0x23})==86399);
    assert(rtc_seconds((uint8_t[]){0,0,0x52})==0);
    assert(rtc_seconds((uint8_t[]){0,0,0x72})==43200);
    assert(rtc_seconds((uint8_t[]){0x80,0,0})<0&&rtc_seconds((uint8_t[]){0,0x2a,0})<0);
    puts("PASS GPIO, RNG200, disabled header buses, RTC BCD and 12/24 hour conversion");
    assert(d.avs==0xfd5d2000&&d.slope==-487&&d.offset==410040);
    assert(d.genet==0xfd580000&&d.genet_irq==189&&d.phy==1);
    assert(d.uart==0xfe201000&&d.uart_irq==153);
    assert(d.sd==0xfe340000&&d.sd_irq==158);
    assert(d.gic==0xff841000&&d.cpu==d.gic+4096);
    assert(d.mbox==0xfe00b880&&d.pm==0xfe100000);
    assert(!d.workspace&&!d.console);
    assert(d.release[1]==0xe0&&d.release[2]==0xe8&&d.release[3]==0xf0);
    assert(!fdt_open_into(blob,blob,sizeof blob));
    assert(d.dma==0xfe007000&&d.dma_mask==0x75&&d.dma_irq[5]==117);
    int dma=fdt_path_offset(blob,"dma");
    assert(dma>=0&&!fdt_setprop_u32(blob,dma,"brcm,dma-channel-mask",0x780));
    d=(PiDevices){0};
    assert(pi_discover(blob,&d)&&!d.dma_mask);
    puts("PASS full DMA channels only, with dedicated interrupt and low RAM alias");
    int cpu=fdt_path_offset(blob,"/cpus/cpu@1");
    assert(cpu>=0&&!fdt_setprop_string(blob,cpu,"status","disabled"));
    d=(PiDevices){0};
    assert(pi_discover(blob,&d)&&d.cpu_mask==13&&!d.release[1]&&d.release[2]==0xe8);
    assert(!fdt_setprop_string(blob,cpu,"status","okay"));
    assert(!fdt_setprop_u64(blob,cpu,"cpu-release-addr",0xf0));
    d=(PiDevices){0};
    assert(pi_discover(blob,&d)&&d.cpu_mask==15&&!d.release[1]&&d.release[3]==0xf0);
    puts("PASS sparse CPU IDs and mismatched firmware slots");
    int node=fdt_path_offset(blob,"/chosen");
    if(node<0)node=fdt_add_subnode(blob,0,"chosen");
    assert(node>=0);
    unsigned char keys[64]={1};
    for(int len=63;len<=64;len++){
        assert(!fdt_setprop(blob,node,"native,console-keys",keys,len));
        d=(PiDevices){0};
        assert(pi_discover(blob,&d)&&!d.console);
    }
    keys[32]=2;
    assert(!fdt_setprop(blob,node,"native,console-keys",keys,64));
    d=(PiDevices){0};
    assert(pi_discover(blob,&d)&&d.console&&!memcmp(d.keys,keys,64));
    assert(!fdt_delprop(blob,node,"native,console-keys"));
    puts("PASS optional console requires two nonempty 32-byte fields");
    const char *args[]={"console=tty native.workspace=sd quiet","native.workspace=ram",
        "native.workspace=sdx","other=native.workspace=sd","native.workspace=sd native.workspace=ram",
        "native.workspace=ram native.workspace=sd","native.workspace=sd native.workspace=sd",""};
    for(unsigned i=0;i<sizeof args/sizeof *args;i++){
        assert(!fdt_setprop_string(blob,node,"bootargs",args[i]));
        d=(PiDevices){0};
        assert(pi_discover(blob,&d)&&d.workspace==(i==0));
    }
    assert(!fdt_setprop_string(blob,node,"bootargs","native.workspace=usb-0123456789abcdef"));
    d=(PiDevices){0};
    assert(pi_discover(blob,&d)&&d.workspace==2&&!memcmp(d.usb_id,"0123456789abcdef",16));
    puts("PASS explicit SD opt-in and ambiguous workspace options");
    int sd=fdt_path_offset(blob,"mmc0");
    assert(sd>=0);
    assert(!fdt_setprop_string(blob,sd,"status","disabled"));
    d=(PiDevices){0};
    assert(pi_discover(blob,&d)&&!d.sd&&!d.sd_irq);
    assert(!fdt_setprop_string(blob,sd,"status","okay"));
    assert(!fdt_setprop_string(blob,sd,"compatible","unsupported,mmc"));
    d=(PiDevices){0};
    assert(pi_discover(blob,&d)&&!d.sd&&!d.sd_irq);
    puts("PASS disabled and unsupported SD controllers skipped");
    int bus=fdt_path_offset(blob,"i2c1");
    assert(bus>=0&&!fdt_setprop_string(blob,bus,"status","okay"));
    int rtc=fdt_add_subnode(blob,bus,"rtc@68");
    assert(rtc>=0&&!fdt_setprop_string(blob,rtc,"compatible","dallas,ds1338"));
    assert(!fdt_setprop_u32(blob,rtc,"reg",0x68));
    bus=fdt_path_offset(blob,"spi0");
    assert(bus>=0&&!fdt_setprop_string(blob,bus,"status","okay"));
    int flash=fdt_subnode_offset(blob,bus,"spidev@0");
    assert(flash>=0&&!fdt_setprop_string(blob,flash,"compatible","jedec,spi-nor"));
    d=(PiDevices){0};
    assert(pi_discover(blob,&d)&&d.i2c==0xfe804000&&d.i2c_irq==149);
    assert(d.spi==0xfe204000&&d.spi_irq==150);
    assert(!fdt_setprop_string(blob,flash,"status","disabled"));
    assert(!fdt_delprop(blob,fdt_path_offset(blob,"i2c1"),"pinctrl-0"));
    d=(PiDevices){0};
    assert(pi_discover(blob,&d)&&!d.spi&&!d.i2c);
    puts("PASS optional I2C and SPI devices require enabled nodes and matching pin groups");
    int usb=fdt_path_offset(blob,"usb");
    assert(usb>=0&&!fdt_setprop_string(blob,usb,"status","okay"));
    assert(!fdt_setprop_string(blob,usb,"dr_mode","host"));
    d=(PiDevices){0};
    assert(pi_discover(blob,&d)&&d.usb==0xfe980000&&d.usb_irq==105&&!d.peripheral);
    assert(!fdt_setprop_string(blob,usb,"dr_mode","peripheral"));
    d=(PiDevices){0};
    assert(pi_discover(blob,&d)&&d.usb&&d.peripheral&&!d.usb_vid);
    node=fdt_path_offset(blob,"/chosen");
    fdt32_t id[]={cpu_to_fdt32(0x10000),cpu_to_fdt32(1)};
    assert(!fdt_setprop(blob,node,"native,usb-identity",id,sizeof id));
    d=(PiDevices){0};
    assert(pi_discover(blob,&d)&&!d.usb_vid);
    id[0]=cpu_to_fdt32(0x1234);
    assert(!fdt_setprop(blob,node,"native,usb-identity",id,sizeof id));
    d=(PiDevices){0};
    assert(pi_discover(blob,&d)&&d.usb_vid==0x1234&&d.usb_pid==1);
    usb=fdt_path_offset(blob,"usb");
    assert(!fdt_setprop_string(blob,usb,"dr_mode","invalid"));
    d=(PiDevices){0};
    assert(pi_discover(blob,&d)&&!d.usb&&!d.usb_irq);
    puts("PASS USB OTG roles, interrupt, missing and invalid device identities");
    assert(!pi_discover(NULL,&d));
    puts("PASS Pi 4 device tree, bus ranges, PHY and IRQs");
}
