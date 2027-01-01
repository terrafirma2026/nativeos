#include "drivers/board/i2c_bcm2711.h"
#include "drivers/board/rtc_ds1338.h"
#include "drivers/board/spi_bcm2711.h"

// These optional header devices are read once. The board timer keeps
// time afterwards. Absent devices leave uptime as the desktop clock.
static unsigned rtc_phase,nor_active,clock_offset;
unsigned arm_clock(unsigned up){return (up+clock_offset)%86400;}

int pi_header_start(void){
    if(!hw.gic||!hw.cpu)return 0;
    if(hw.i2c&&hw.i2c_irq&&!(read32(hw.i2c+4)&1)){
        gpio_function(2,4);gpio_function(3,4);
        write32(hw.i2c+0x14,6000);
        gic_enable(hw.i2c_irq);
        device("I2C1",hw.i2c,0x0c8000,hw.i2c_irq,"BSC1");
        rtc_phase=1;
        bsc.data[0]=0;
        bsc_start(0x68,1,0);
    }
    if(hw.spi&&hw.spi_irq&&!(read32(hw.spi)&0x80)){
        gpio_write(8,1);gpio_function(8,1);
        for(unsigned i=9;i<=11;i++)gpio_function(i,4);
        write32(hw.spi+8,65534);
        gic_enable(hw.spi_irq);
        device("SPI0",hw.spi,0x0c8000,hw.spi_irq,"BCM2711 SPI");
        nor_active=1;
        const uint8_t id[]={0x9f,0,0,0};
        spi_start(id,sizeof id);
    }
    return rtc_phase||nor_active;
}
int pi_header_done(int timeout){
    if(timeout){
        __asm__ volatile("msr daifset,#2":::"memory");
        if(rtc_phase&&!bsc.result)bsc_stop(-1);
        if(nor_active&&!spi0.result)spi_stop(-1);
        __asm__ volatile("msr daifclr,#2; isb":::"memory");
    }
    if(rtc_phase&&bsc.result){
        if(rtc_phase==1&&bsc.result>0&&!timeout){
            rtc_phase=2;
            bsc_start(0x68,3,1);
        }else{
            int sec=rtc_phase==2&&bsc.result>0?rtc_seconds(bsc.data):-1;
            if(sec>=0){
                clock_offset=(unsigned)sec+86400-arm_ms()/1000%86400;
                device("Real-time clock",hw.i2c,0x080300,hw.i2c_irq,"DS13xx");
                arm_log("I2C clock ready\n");
            }else arm_log("I2C clock unavailable\n");
            rtc_phase=0;
        }
    }
    if(nor_active&&spi0.result){
        if(spi0.result>0&&spi0.data[1]&&spi0.data[1]!=255){
            static char name[]="SPI NOR 000000";
            for(unsigned i=0;i<6;i++)
                name[8+i]="0123456789ABCDEF"[(spi0.data[1+i/2]>>(i&1?0:4))&15];
            device(name,hw.spi,0x058000,hw.spi_irq,"JEDEC ID");
            arm_log(name);arm_log("\n");
        }else arm_log("SPI device unavailable\n");
        nor_active=0;
    }
    return !rtc_phase&&!nor_active;
}
