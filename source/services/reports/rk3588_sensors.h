// Read-only snapshot for the desktop and SSH. No conversion requests,
// changes to fan control, or synthetic input events.
#include "format.h"
unsigned board_sensor_report(unsigned char *out,unsigned cap){
    Report text={out,0,cap},*r=&text;
    static const char *const zone[]={"Package","Big 0-1","Big 2-3","Little","Centre","GPU","NPU"};
    for(unsigned i=0;i<TS_CHANNELS;i++)if(thermal.base&&(thermal.sources&(1u<<i))){
        unsigned t=ts_degrees(ts_raw(i));
        SAY(zone[i]);SAY(" ");
        if(t){DEC(t);SAY(" C");}else SAY("unavailable");
        ENDL();
    }
    if(fan.base&&fan.period){
        SAY("Fan PWM ");DEC((100*fan.duty+fan.period/2)/fan.period);SAY("%");ENDL();
    }
    if(!sar.base)SAY("Analog buttons unavailable");
    else if(sar.due)SAY("Analog buttons starting");
    else{
        unsigned known=sar.known,down=sar.down;
        for(unsigned i=0;i<SAR_KEYS;i++)if(sar.channels&(1u<<i)){
            if(i&&(sar.channels&1))ENDL();
            unsigned bit=1u<<i;
            SAY(i?"Recovery":"Mask ROM");
            SAY(!(known&bit)?" waiting":down&bit?" down":" up");
            SAY(" | presses ");DEC(sar.key[i].presses);
        }
    }
    return r->n;
}
#undef DEC
#undef HEX
#undef SAY
#undef ENDL
