#pragma once
// DS13xx and HYM8563 both supply packed seconds, minutes and hours.
// The caller checks chip-specific validity bits before accepting the sample.
static int rtc_bcd(unsigned v){
    return (v&15)>9?-1:(int)((v>>4)*10+(v&15));
}
static inline int rtc_seconds(const uint8_t *p){
    int s=rtc_bcd(p[0]),m=rtc_bcd(p[1]);
    if(s<0||s>59||m<0||m>59||(p[2]&128))return -1;
    int h=rtc_bcd(p[2]&63);
    if(p[2]&64){
        h=rtc_bcd(p[2]&31);
        if(h<1||h>12)return -1;
        h=h%12+((p[2]&32)?12:0);
    }
    return h<0||h>23?-1:h*3600+m*60+s;
}

static unsigned clock_offset;
static inline void rtc_sync(unsigned sec,unsigned up){
    clock_offset=sec+86400-up%86400;
}
unsigned arm_clock(unsigned up){return (up%86400+clock_offset)%86400;}
