// PC real-time clock, used when firmware GetTime is no longer available.
static uint8_t rtc_reg(uint8_t index){
    uint8_t v;
    __asm__ volatile("outb %0,$0x70; inb $0x71,%0":"=a"(v):"0"(index):"memory");
    return v;
}
typedef struct {unsigned year,month,day,hour,minute,second;} PcTime;
static int rtc_sample(PcTime *out){
    if(rtc_reg(10)&128)return 0;
    unsigned mode=rtc_reg(11);
    unsigned v[]={rtc_reg(0),rtc_reg(2),rtc_reg(4),rtc_reg(7),rtc_reg(8),rtc_reg(9)};
    if((rtc_reg(10)&128)||rtc_reg(0)!=v[0]||(mode&128))return 0;
    unsigned pm=v[2]&128;
    v[2]&=127;
    if(!(mode&4))for(unsigned i=0;i<6;i++){
        if((v[i]&15)>9||v[i]>0x99)return 0;
        v[i]=10*(v[i]>>4)+(v[i]&15);
    }
    if(!(mode&2))v[2]=v[2]%12+(pm?12:0);
    if(v[2]>=24||v[1]>=60||v[0]>=60)return 0;
    *out=(PcTime){2000+v[5],v[4],v[3],v[2],v[1],v[0]};
    return 1;
}
