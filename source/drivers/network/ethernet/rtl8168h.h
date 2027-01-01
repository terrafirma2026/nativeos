// RTL8168H receive path, single DMA queue. events.h enables MSI after initialization.
// Reference: Realtek r8168 8.057.00, rtl8168_exit_oob,
// rtl8168_nic_reset, rtl8168_hw_config and rtl8168_set_rx_q_num.
static void delay100(void){
    io_delay(ticks_us(100));
}
static void soft_reset(void){
    R16(0x3c)=0; R16(0x3e)=0xffff;
    R32(0x44)&=~0x3fu;
    R8(0xf2)|=8;
    io_delay(ticks_ms(2));
    (void)io_register(&R32(0x40),4,0x800,0x800,ticks_ms(1),ticks_us(100));
    (void)io_register(&R8(0xd3),1,0x30,0x30,ticks_ms(1),ticks_us(100));
    io_delay(ticks_ms(2));
    R8(0x37)=0x10;
    delay100();
    (void)io_register(&R8(0x37),1,0x10,0,ticks_us(9900),ticks_us(100));
    if(R8(0x37)&0x1c)stop("RTL8168 reset timeout");
    R32(0x44)=7u<<8;
    R16(0x3c)=0;R16(0x3e)=0xffff;
}
static int fifo_ready(void){
    delay100();
    return io_register(&R8(0xd3),1,2,2,ticks_us(4100),ticks_us(100));
}
static void shared_fifo(void){
    soft_reset();
    unsigned fifo_stage=0;
    R8(0xd3)&=0x7f;
    UINT16 ctrl=mac_read(0xe8de);
    if(ctrl==0xffff)stop("RTL8168 FIFO register unavailable");
    mac_write(0xe8de,ctrl&0xbfff);
    if(fifo_ready())fifo_stage|=1;
    mac_write(0xe8de,mac_read(0xe8de)|0x8000);
    if(fifo_ready())fifo_stage|=2;
    if(fifo_stage!=3 || (R8(0xd3)&0x80))stop("RTL8168 shared FIFO not ready");
}
static UINT32 eri_get(UINT32 offset){
    R32(0x74)=0xf000u|offset;
    if(!eri_ready(1))stop("RTL8168 extended read timeout");
    return R32(0x70);
}
static void eri_put(UINT32 offset,UINT32 mask,UINT32 value){
    if(!eri_set(offset,mask,value))stop("RTL8168 extended write timeout");
}
static void queue_setup(void){
    R8(0x50)=0xc0;
    R8(0xec)=0x3f;
    R16(0xe2)=0; // no interrupt moderation
    R32(0x20)=(UINTN)ring->t;R32(0x24)=0;
    R32(0xe4)=(UINTN)ring->r;R32(0xe8)=0;
    R32(0x40)=(3u<<24)|(7u<<8)|(1u<<7);
    if(!setup_filter())stop("RTL8168 filter configuration failed");
    // Common RTL8168H settings for methods 30, 35 and 36.
    if(method==35||method==36)mac_write(0xd438,mac_read(0xd438)|3);
    mac_write(0xe056,mac_read(0xe056)&0xff0f);
    mac_write(0xe052,(mac_read(0xe052)&0x1ff7)|0x8000);
    mac_write(0xd420,(mac_read(0xd420)&0xf000)|0x045f);
    mac_write(0xe0d6,(mac_read(0xe0d6)&0xfe00)|0x017f);
    R8(0x57)=4;
    R8(0xd0)|=0xc0;
    R8(0xf2)|=0x40;
    eri_put(0xb8,15,0); // RSS disabled
    mac_write(0xe054,0);
    eri_put(0x5f0,3,0x4000);
    eri_put(0x1b0,3,eri_get(0x1b0)&0xeffc);
    UINT32 q=eri_get(0xc0);
    eri_put(0xc0,3,q&0xffe3u);
    unsigned queues_after=(eri_get(0xc0)>>2)&7;
    if(queues_after || eri_get(0xb8))stop("RTL8168 single RX queue setup failed");
    mac_write(0xe098,0x0aa2);
    R16(0xe0)=(R16(0xe0)&0x2000)|1;
    R16(0xda)=RX_BYTES;
    R8(0xf2)&=~8u;
    R8(0x50)=0;
    delay100();
    // 16-byte type-1 descriptors, RSS off. Preserve the method-specific
    // reserved fields and reject any readback in type-2 format.
    UINT32 mode=(R32(0x44)&0xfe7e5880u)|0xcf0au;
    R32(0x44)=mode;
    if((R32(0x44)&(1u<<24)) || R16(0xda)!=RX_BYTES)
        stop("RTL8168 RX descriptor format mismatch");
    if(R32(0x20)!=(UINTN)ring->t||R32(0xe4)!=(UINTN)ring->r||
       R32(0x24)||R32(0xe8))stop("NIC did not accept descriptor rings");
}
