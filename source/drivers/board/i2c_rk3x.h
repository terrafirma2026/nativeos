// Rockchip register access with hardware repeated START for reads. Each IRQ advances
// one phase. The caller owns a single transfer until STOP or deadline.
enum {RK_WRITE=4,RK_READ=8,RK_START=16,RK_STOP=32,RK_NACK=64};
typedef struct {
    uintptr_t base;
    unsigned irq,mhz,bytes,divider,ctrl;
    volatile unsigned phase;
    volatile int result;
    unsigned sampled,tx;
    uint8_t data[32];
} RkI2c;
static int rk_i2c_begin(RkI2c *bus,unsigned addr,unsigned reg,unsigned n,unsigned tx){
    uintptr_t b=bus->base;
    unsigned mhz=bus->mhz;
    if(!b||!n||n>sizeof bus->data||addr>127||reg>255||bus->phase||bus->result||
       (mhz!=100&&mhz!=200)||read32(b+0x18)||(read32(b)&0x19))return 0;
    bus->divider=read32(b+4);
    bus->ctrl=read32(b)&0xff00;
    bus->bytes=n;
    bus->tx=tx;
    bus->result=0;
    bus->phase=RK_START;
    // 6.4 us each half-period at either parent rate. Standard mode,
    // ample START/STOP setup and SDA update at 3/8 of SCL low.
    write32(b+4,(mhz*4/5-1)*0x10001);
    if(!tx){
        write32(b+8,0x1000000|(addr<<1));
        write32(b+12,0x1000000|reg);
    }
    write32(b+0x1c,0x7f);
    write32(b+0x18,RK_START|RK_NACK);
    write32(b,tx?0x249:0x24b); // SDA timing, stop on NACK, START, register TX, enable
    return 1;
}
static int rk_i2c_read(RkI2c *bus,unsigned addr,unsigned reg,unsigned n){
    return rk_i2c_begin(bus,addr,reg,n,0);
}
static inline int rk_i2c_write8(RkI2c *bus,unsigned addr,unsigned reg,unsigned value){
    if(value>255)return 0;
    return rk_i2c_begin(bus,addr,reg,3,(addr<<1)|(reg<<8)|(value<<16));
}
static void rk_i2c_finish(RkI2c *bus,int result){
    uintptr_t b=bus->base;
    write32(b+0x18,0);
    write32(b,bus->ctrl);
    write32(b+0x1c,0x7f);
    write32(b+4,bus->divider);
    bus->phase=0;
    bus->result=result;
}
static int rk_i2c_irq(RkI2c *bus,unsigned id){
    if(id!=bus->irq||!bus->phase)return 0;
    uintptr_t b=bus->base;
    unsigned bits=read32(b+0x1c)&0x7f;
    write32(b+0x1c,bits);
    if(bus->phase==RK_STOP){
        if(bits&RK_STOP)rk_i2c_finish(bus,bus->bytes&&!(bits&RK_NACK)?1:-1);
        return 1;
    }
    if(bits&RK_NACK)bus->bytes=0;
    else if(!(bits&bus->phase))return 1;
    else if(bus->phase==RK_START){
        bus->phase=bus->tx?RK_WRITE:RK_READ;
        write32(b,bus->tx?0x241:0x263); // release START, NACK the last received byte
        if(bus->tx)write32(b+0x100,bus->tx);
        write32(b+0x18,bus->phase|RK_NACK);
        write32(b+(bus->tx?0x10:0x14),bus->bytes);
        return 1;
    }else if(!bus->tx){
        uint32_t word=0;
        for(unsigned i=0;i<bus->bytes;i++){
            if(!(i&3))word=read32(b+0x200+i);
            bus->data[i]=word;
            word>>=8;
        }
        bus->sampled=arm_ms()/1000;
    }
    bus->phase=RK_STOP;
    write32(b+0x18,RK_STOP);
    write32(b,bus->tx?0x251:0x253);
    return 1;
}
static int rk_i2c_complete(RkI2c *bus,int timeout){
    if(!bus->result){
        if(!timeout)return 0;
        // Drain an in-flight IRQ before disabling the controller.
        gic_route(bus->irq,0);
        if(!bus->result)rk_i2c_finish(bus,-1);
        bus->mhz=0; // quarantine a controller that missed its deadline
    }
    int result=bus->result;
    bus->result=0;
    return result;
}
