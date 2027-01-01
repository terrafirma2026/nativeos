// Disk format is fixed-width, with no pointers or C bit fields. The two
// records alternate. A failed write cannot destroy the last good record.
#include "ui/desktop/blank_options.h"
#include "core/cpu/target.h"
enum { SETTINGS_V2=0x3254534e, DISPLAY_PROFILES=4 };
typedef struct {
    uint64_t sink;
    uint32_t id,w,h,rate;
    int32_t x,y;
} SavedMonitor;
typedef struct {
    uint32_t adapter,count,scale,main;
    SavedMonitor entry[DISPLAY_MAX];
} DisplayProfile;
typedef struct {
    DisplayProfile profile[DISPLAY_PROFILES];
    SoundPreferences audio;
    uint32_t solid;
    // The high byte of the original 0/1 clock flag was always zero (1x).
    uint8_t clock_off,pointer_step;
    uint16_t blank_minutes;
    uint32_t cpu,mhz;
} Preferences;
typedef struct {
    uint32_t magic,bytes;
    uint64_t sequence;
    Preferences value;
    uint32_t reserved,crc;
} SettingsRecord;
_Static_assert(sizeof(SettingsRecord)==1168,"unexpected settings record format");
static Preferences preferences;
static const char *const settings_path[]={"/workspace/.native-settings.0","/workspace/.native-settings.1"};
static uint64_t settings_sequence;
static uint32_t settings_last_crc;
static uint32_t settings_crc(const void *p,unsigned size){
    return ~crc_feed(~0u,(const uint8_t *)p,size);
}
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
static int settings_valid(const SettingsRecord *s){
    const Preferences *p=&s->value;
    if(!s->sequence||s->reserved||s->crc!=settings_crc(s,offsetof(SettingsRecord,crc))||
       p->solid>1||p->clock_off>1||p->pointer_step>3||!blank_minutes_valid(p->blank_minutes)||
       !sound_preferences_valid(&p->audio)||
       (p->mhz&&(!p->cpu||!frequency_mhz(p->mhz))))return 0;
    for(unsigned i=0;i<DISPLAY_PROFILES;i++)
        if(p->profile[i].count&&!valid_profile(p->profile+i))return 0;
    return 1;
}
// 0 missing, 1 complete, -1 unavailable or unrelated. Never truncate a
// file because its path happens to match a reserved settings slot.
static int settings_read(unsigned slot,SettingsRecord *dst){
    const char *path=settings_path[slot];
    unsigned a[3],h,n=0;
    int r=ws_stat(path,0,a);
    if(r==2)return 0;
    if(r||a[2]||a[0]!=sizeof *dst||(a[1]&0170000)!=0100000||ws_open(path,1,&h))return -1;
    r=ws_io(h,0,0,(uint8_t *)dst,sizeof *dst,&n);
    return ws_close(h)||r||n!=sizeof *dst?-1:1;
}
static int settings_latest(SettingsRecord records[2],int state[2]){
    int newest=-1;
    for(int i=0;i<2;i++){
        SettingsRecord *r=records+i;
        state[i]=settings_read(i,r);
        if(state[i]!=1)continue;
        if(r->magic!=SETTINGS_V2||r->bytes!=sizeof *r){state[i]=-1;continue;}
        if(!settings_valid(r)){state[i]=-2;continue;}
        if(newest<0||r->sequence>records[newest].sequence)newest=i;
    }
    if(state[0]==1&&state[1]==1&&records[0].sequence==records[1].sequence&&
       records[0].crc!=records[1].crc)return -2;
    return newest;
}
static void settings_accept(const SettingsRecord *record){
    settings_sequence=record->sequence;
    settings_last_crc=record->crc;
}
static int settings_commit(const Preferences *snapshot){
    SettingsRecord records[2];int state[2];
    int prior=settings_latest(records,state);
    if(prior==-2)return 0;
    if(prior>=0){
        SettingsRecord *r=records+prior;
        // Another writer may have changed the same workspace over SFTP.
        if(r->sequence!=settings_sequence||r->crc!=settings_last_crc)return 0;
        if(eq((const uint8_t *)&r->value,(const uint8_t *)snapshot,sizeof *snapshot))return 1;
    }else if(settings_sequence)return 0;
    int next=prior>=0?prior^1:state[0]?1:0;
    if(state[next]==-1||(state[next]==-2&&prior<0)||settings_sequence==UINT64_MAX)return 0;
    SettingsRecord *r=records+next,*check=records+(next^1);
    *r=(SettingsRecord){.magic=SETTINGS_V2,.bytes=sizeof *r,
                        .sequence=settings_sequence+1,.value=*snapshot};
    r->crc=settings_crc(r,offsetof(SettingsRecord,crc));
    if(!settings_valid(r))return 0;
    unsigned h,n=0;
    if(ws_open(settings_path[next],state[next]?2:2|8|32,&h))return 0;
    int rc=ws_io(h,1,0,(uint8_t *)r,sizeof *r,&n);
    if(ws_close(h)||rc||n!=sizeof *r){
        // The exclusive create and cleanup share the same workspace lock.
        // A short first write must not strand a foreign-looking file.
        if(!state[next])ws_change(13,settings_path[next],NULL);
        return 0;
    }
    if(settings_read(next,check)!=1||
       !eq((const uint8_t *)r,(const uint8_t *)check,sizeof *r))return 0;
    settings_accept(r);
    return 1;
}
