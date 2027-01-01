// Use the actual boot sample and elapsed-time functions with a synthetic TSC.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <efi.h>

static uint64_t hz,now;
static uint64_t ticks(void){return now;}
#include "core/timers/calendar.h"

static void expect(unsigned y,unsigned m,unsigned d,unsigned h,unsigned min,unsigned s){
    EFI_TIME t;
    assert(wall_calendar(now,&t));
    assert(t.Year==y&&t.Month==m&&t.Day==d&&t.Hour==h&&t.Minute==min&&t.Second==s);
}
int main(void){
    EFI_TIME t={.Year=1970,.Month=1,.Day=1};
    hz=1000000;
    assert(!wall_calendar(now,&t));
    assert(!wall_seed((EFI_TIME){.Year=2100,.Month=2,.Day=29},now));
    assert(!wall_calendar(now,&t));
    assert(wall_seed(t,now));
    hz=0;
    assert(!wall_calendar(now,&t));
    hz=1000000;
    expect(1970,1,1,0,0,0);
    puts("PASS RTC unavailable without a valid boot sample and tick rate, valid epoch zero");

    // Advance by exact days from the epoch, independently of wall_seed's
    // month arithmetic. Cover all Gregorian century and leap boundaries.
    static const unsigned lengths[]={31,28,31,30,31,30,31,31,30,31,30,31};
    for(unsigned y=1970;y<=9999;y++){
        int leap=y%400==0||(y%4==0&&y%100!=0);
        for(unsigned m=1;m<=12;m++){
            unsigned n=lengths[m-1]+(m==2&&leap);
            for(unsigned d=1;d<=n;d++){
                expect(y,m,d,0,0,0);
                now+=86400*hz;
            }
        }
    }
    assert(native_walltime()==UINT64_C(253402300800)&&!wall_calendar(now,&t));
    now--;
    expect(9999,12,31,23,59,59);
    puts("PASS RTC Gregorian conversion for every day from 1970 through 9999 and upper bound");

    now=UINT64_MAX-hz/2;
    t=(EFI_TIME){.Year=2024,.Month=2,.Day=28,.Hour=23,.Minute=59,.Second=59};
    assert(wall_seed(t,now));
    now+=hz-1;
    expect(2024,2,28,23,59,59);
    now++;
    expect(2024,2,29,0,0,0);
    now+=(86400+12*3600+34*60+56)*hz;
    expect(2024,3,1,12,34,56);
    assert(wall_epoch==UINT64_C(1709164799)&&wall_tick==UINT64_MAX-hz/2);
    puts("PASS RTC whole seconds, TSC wrap, leap midnight and unchanged boot sample");
}
