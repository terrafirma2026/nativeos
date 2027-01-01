// The local Console and ARM SSH share this report. Only the local
// Console can request a memory check. A normal query submits no commands.
#include "format.h"
unsigned board_gpu_report(unsigned char *out,unsigned cap,int check){
    Report text={out,0,cap},*r=&text;
    SAY("Framebuffer | RGA2E ");SAY(rga.routed?"attached":"inactive");
    if(!mali.base){SAY(" | Mali unavailable");return r->n;}
    ENDL();SAY("Mali-G610 | ");
    const char *reason=mali_probe();
    if(reason){SAY(reason);return r->n;}
    SAY("ID ");HEX(mali.id,8);SAY(" | shader cores ");DEC(__builtin_popcountll(mali.shaders));
    SAY(" | L2 slices ");DEC(__builtin_popcountll(mali.l2));
    ENDL();SAY("MMU | VA ");DEC(mali.mmu&255);SAY(" | PA ");DEC((mali.mmu>>8)&255);
    SAY(" | address spaces ");DEC(__builtin_popcount(mali.spaces));
    ENDL();SAY("GPU cycle counter ");DEC(mali_cycles(&mali));
    ENDL();SAY("Last check | ");SAY(check?mali_begin(&mali,mali_slot,NULL,0,0):mali.result?mali.result:"idle");
    SAY(" | completed ");DEC(mali.count);
    if(mali.version){ENDL();SAY("CSF interface ");HEX(mali.version,8);}
    ENDL();SAY("Mali desktop | ");
    SAY(mali_frames<0?"fenced":mali_frames?"active":"inactive");
    if(mali_frames>0){SAY(" | submitted ");DEC(mali.fw.queue.sequence-1);}
    return r->n;
}
#undef DEC
#undef HEX
#undef SAY
#undef ENDL
