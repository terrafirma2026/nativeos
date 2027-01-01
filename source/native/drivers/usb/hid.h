// Native HID input plans. Only the attach path interprets descriptors.
#ifndef NATIVE_HID_H
#define NATIVE_HID_H
#include <stdint.h>
enum { HID_IDS=8,HID_BUTTONS=16,HID_MAX_DESCRIPTOR=2048,HID_PACKET=1024 };
enum { HID_KEYS=1,HID_POINTER=2 };
typedef struct {
    uint16_t bytes;
    uint8_t id,led,led_id;
} HidKeys;
typedef struct { uint16_t bit;uint8_t width; } HidAxis;
typedef struct {
    uint16_t bytes,buttons,button_bit[HID_BUTTONS];
    uint8_t id,keys;
    HidAxis x,y,wheel;
} HidReport;
typedef struct {
    HidReport report[HID_IDS];
    uint8_t slot[256]; // Report ID to one-based plan index. Zero skips unknown IDs.
    uint8_t count;
    HidKeys key;
} HidLayout;
typedef struct { int x,y,wheel;unsigned buttons; } HidMotion;
typedef struct { unsigned page,size,count,id,minimum; } HidGlobals;
typedef struct { unsigned usage[32],used,first,last; } HidLocal;

static unsigned hid_usage(const HidLocal *l,unsigned i){
    if(i<l->used)return l->usage[i];
    i-=l->used;
    return l->first&&l->last>=l->first&&i<=l->last-l->first?l->first+i:0;
}
static HidReport *hid_id(HidLayout *layout,unsigned id){
    unsigned slot=layout->slot[id];
    if(slot)return &layout->report[slot-1];
    if(layout->count==HID_IDS)return 0;
    HidReport *r=&layout->report[layout->count];
    r->id=id;layout->slot[id]=++layout->count;
    return r;
}
// Account for all Input bits, including constants and unrelated collections.
// Output and Feature reports have their own independent offsets.
static int hid_input(HidLayout *layout,uint16_t *offset,HidGlobals g,const HidLocal *l,unsigned flags,unsigned app){
    unsigned bit=offset[g.id];
    if(!g.size||!g.count||g.count>(HID_PACKET*8-bit)/g.size)return 0;
    offset[g.id]=bit+g.size*g.count;
    // Vendor reports and padding advance their own bit cursors. They
    // never consume a slot in the hot input dispatch table.
    if((flags&1)||!app)return 1;
    // Recognise the standard modifier byte and six-key array, including
    // numbered reports. Only the descriptor can establish these offsets.
    if(app==HID_KEYS){
        if(g.page!=7||g.minimum)return 1;
        if(!bit&&g.size==1&&g.count==8&&(flags&7)==2&&
           l->first==0x700e0&&l->last==0x700e7){
            HidReport *r=hid_id(layout,g.id);
            if(!r)return 0;
            r->keys=1;
        }else if(bit==16&&g.size==8&&g.count==6&&!(flags&7)&&
                 l->first==0x70000&&l->last>=0x70004&&l->last<=0x700ff){
            unsigned slot=layout->slot[g.id];
            if(slot&&layout->report[slot-1].keys)layout->report[slot-1].keys=2;
        }
        return 1;
    }
    if(!(flags&2)||(!l->used&&!l->first))return 1;
    int relative=(flags&4)&&g.size>=2&&g.size<=16;
    if(!relative&&g.size!=1)return 1;
    for(unsigned i=0;i<g.count&&i<64;i++,bit+=g.size){
        unsigned u=hid_usage(l,i),button=u-0x90001;
        int axis=relative&&(u==0x10030||u==0x10031||u==0x10038);
        if(!axis&&(g.size!=1||button>=HID_BUTTONS))continue;
        HidReport *r=hid_id(layout,g.id);
        if(!r)return 0;
        if(axis){
            HidAxis *a=u==0x10030?&r->x:u==0x10031?&r->y:&r->wheel;
            *a=(HidAxis){bit,g.size};
        }else{
            r->buttons|=1u<<button;r->button_bit[button]=bit;
        }
    }
    return 1;
}
static int hid_parse(HidLayout *layout,const uint8_t *d,unsigned len,unsigned packet){
    *layout=(HidLayout){0};
    if(!d||!len||len>HID_MAX_DESCRIPTOR||!packet||packet>HID_PACKET)return 0;
    HidGlobals g={0},stack[4];
    HidLocal local={0};
    unsigned depth=0,sp=0,app=0,app_depth=0,numbered=0;
    uint16_t input[256]={0};
    uint8_t output[256]={0};
    for(unsigned pos=0;pos<len;){
        unsigned tag=d[pos++],n=tag&3,v=0;
        if(n==3)n=4;
        if(tag==254||n>len-pos)return 0;
        for(unsigned j=0;j<n;j++)v|=(unsigned)d[pos++]<<(8*j);
        unsigned usage=n==4?v:(g.page<<16)|v;
        switch(tag&252){
        case 0x04:if(v>65535)return 0;g.page=v;break;
        case 0x14:g.minimum=v;break;
        case 0x74:g.size=v;break;
        case 0x94:g.count=v;break;
        case 0x84:if(n!=1||!v)return 0;g.id=v;break;
        case 0xa4:if(n||sp==4)return 0;stack[sp++]=g;break;
        case 0xb4:if(n||!sp)return 0;g=stack[--sp];break;
        case 0x08:if(local.used<32)local.usage[local.used++]=usage;break;
        case 0x18:local.first=usage;break;
        case 0x28:
            if(usage<local.first||((usage^local.first)>>16))return 0;
            local.last=usage;break;
        case 0xa0:
            if(++depth>32)return 0;
            if(!app&&v==1){
                unsigned u=hid_usage(&local,0);
                app=u==0x10002?HID_POINTER:u==0x10006?HID_KEYS:0;
                app_depth=depth;
            }
            break;
        case 0xc0:
            if(!depth)return 0;
            if(depth==app_depth)app=0;
            depth--;break;
        case 0x80:
            if(g.id)numbered=1;
            if(!depth||!hid_input(layout,input,g,&local,v,app))return 0;
            break;
        case 0x90:{
            unsigned bit=output[g.id];
            // Only drive a verified one-byte lock LED report.
            if(!bit&&app==HID_KEYS&&(v&7)==2&&g.size==1&&g.count>=3&&g.count<=8&&
               local.first==0x80001&&local.last==0x80000+g.count){
                layout->key.led=1;layout->key.led_id=g.id;
            }
            if(!depth||!g.size||!g.count)return 0;
            unsigned end=g.size>8||g.count>8?9:bit+g.size*g.count;
            if(g.id==layout->key.led_id&&(end>8||(bit&&!(v&1))))layout->key.led=0;
            output[g.id]=end>8?9:end;
            break;
        }
        case 0xb0:break;
        default:if(!(tag&12))return 0;
        }
        if(!(tag&12))local.used=local.first=local.last=0;
    }
    if(sp||depth||(numbered&&input[0]))return 0;
    unsigned roles=0;
    for(unsigned i=0;i<layout->count;i++){
        HidReport *r=layout->report+i;
        // Cache the wire length including the optional report ID.
        r->bytes=(input[r->id]+7)/8+!!r->id;
        if(r->bytes>packet)return 0;
        // Keyboard dispatch uses its own plan and can share a pointer ID.
        if(!(r->x.width||r->y.width||r->wheel.width||r->buttons))layout->slot[r->id]=0;
        if(r->x.width&&r->y.width)roles|=HID_POINTER;
        if(r->keys==2&&!(roles&HID_KEYS)){
            layout->key.bytes=r->bytes;
            layout->key.id=r->id;roles|=HID_KEYS;
        }
    }
    return roles;
}
static const uint8_t *hid_keyboard(const HidKeys *k,const uint8_t *p,unsigned n){
    if(!k->bytes)return n==8?p:0; // negotiated boot alternate
    if(n<k->bytes||(k->id&&p[0]!=k->id))return 0;
    return p+!!k->id;
}
static int hid_delta(const uint8_t *p,HidAxis field){
    if(!field.width)return 0;
    unsigned shift=field.bit&7,n=(shift+field.width+7)/8,value=0;
    p+=field.bit/8;
    for(unsigned i=0;i<n;i++)value|=(unsigned)p[i]<<(8*i);
    unsigned sign=1u<<(field.width-1);
    value=(value>>shift)&(2*sign-1);
    return (int)(value^sign)-(int)sign;
}
static int hid_decode(const HidLayout *layout,const uint8_t *p,unsigned n,HidMotion *m){
    if(!n)return 0;
    unsigned slot=layout->slot[0];
    if(!slot)slot=layout->slot[*p++];
    if(!slot)return 0;
    const HidReport *r=&layout->report[slot-1];
    if(n<r->bytes)return 0;
    m->x=hid_delta(p,r->x);m->y=hid_delta(p,r->y);m->wheel=hid_delta(p,r->wheel);
    m->buttons&=~(unsigned)r->buttons;
    for(unsigned mask=r->buttons;mask;mask&=mask-1){
        unsigned j=__builtin_ctz(mask),bit=r->button_bit[j];
        if(p[bit/8]&(1u<<(bit&7)))m->buttons|=1u<<j;
    }
    return 1;
}
#endif
