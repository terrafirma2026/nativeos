// Saved geometry is relative to the primary output. Timing requests remain optional.
enum { DISPLAY_PROFILES=4 };
typedef struct {
    uint64_t sink;
    uint32_t id,w,h,rate;
    int32_t x,y;
} SavedMonitor;
typedef struct {
    uint32_t adapter,count,scale,main;
    SavedMonitor entry[DISPLAY_MAX];
} DisplayProfile;
static int valid_scale(unsigned v){return v>=75&&v<=200&&v%25==0;}
static int valid_profile(const DisplayProfile *p){
    if(!p->count||p->count>DISPLAY_MAX||!valid_scale(p->scale))return 0;
    int primary=0;
    for(unsigned i=0;i<p->count;i++){
        const SavedMonitor *e=p->entry+i;
        if(!e->id||e->w>16384||e->h>16384||!!e->w!=!!e->h||
           e->x< -16384||e->x>16384||e->y< -16384||e->y>16384||
           (e->rate&&(!e->w||e->rate>1000001)))return 0;
        if(e->id==p->main)primary=e->w&&!e->x&&!e->y;
        for(unsigned j=0;j<i;j++)if(p->entry[j].id==e->id)return 0;
    }
    return primary;
}
