#pragma once
// Seed the desktop and NTFS clock once from UEFI or CMOS.
static uint64_t wall_epoch,wall_tick;
static int wall_valid;
static int wall_seed_fields(unsigned year,unsigned month,unsigned day,unsigned hour,unsigned minute,unsigned second,uint64_t tick){
    static const UINT8 days_in_month[]={31,28,31,30,31,30,31,31,30,31,30,31};
    if(year<1970||year>9999||!month||month>12||!day||
       hour>23||minute>59||second>59)return 0;
    unsigned leap=month==2&&!(year%4)&&(year%100||!(year%400));
    if(day>days_in_month[month-1]+leap)return 0;
    unsigned y=year-(month<=2),mo=month>2?month-3:month+9;
    uint64_t days=y*365+y/4-y/100+y/400+(153*mo+2)/5+day-1-719468;
    wall_epoch=days*86400+hour*3600+minute*60+second;
    wall_tick=tick;
    wall_valid=1;
    return 1;
}
static inline uint64_t wall_seconds(uint64_t now){
    return wall_valid&&hz?wall_epoch+(now-wall_tick)/hz:0;
}
uint64_t native_walltime(void){
    return wall_seconds(ticks());
}
