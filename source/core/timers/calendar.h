// Recover the firmware calendar fields from the same boot sample and
// elapsed whole seconds as the desktop and NTFS. No timezone conversion.
#ifndef NATIVE_CALENDAR_H
#define NATIVE_CALENDAR_H
#include "epoch.h"
static int wall_seed(EFI_TIME t,uint64_t tick){
    return wall_seed_fields(t.Year,t.Month,t.Day,t.Hour,t.Minute,t.Second,tick);
}
static int wall_calendar(uint64_t now,EFI_TIME *out){
    if(!wall_valid||!hz)return 0;
    uint64_t seconds=wall_seconds(now);
    if(seconds<wall_epoch||seconds>=UINT64_C(253402300800))return 0; // year 10000

    // Invert wall_seed's March-based calendar. February ends the year,
    // so the final leap day belongs to the last block in each cycle.
    unsigned days=(unsigned)(seconds/86400)+719468;
    unsigned year=400*(days/146097);
    days%=146097;
    unsigned centuries=days/36524;
    if(centuries==4)centuries=3;
    days-=centuries*36524;
    year+=100*centuries+4*(days/1461);
    days%=1461;
    unsigned years=days/365;
    if(years==4)years=3;
    days-=years*365;
    year+=years;
    unsigned month=(5*days+2)/153;
    unsigned day=days-(153*month+2)/5+1;
    unsigned time=seconds%86400;
    *out=(EFI_TIME){.Year=year+(month>=10),.Month=month<10?month+3:month-9,.Day=day,
                    .Hour=time/3600,.Minute=time/60%60,.Second=time%60};
    return 1;
}
#endif
