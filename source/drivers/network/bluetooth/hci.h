// HCI command credit and LE device discovery belong to the individual radio.
#pragma once
#include <stdint.h>
enum { BT_START, BT_FIRMWARE, BT_LOADING, BT_READY, BT_SCANNING, BT_FAILED };
typedef struct {uint8_t address[6],type;int8_t rssi;char name[25];} BtPeer;
typedef struct BtRadio BtRadio;
struct BtRadio {
    int (*send)(BtRadio *,const uint8_t *,unsigned);
    void (*change)(BtRadio *);
    unsigned state,opcode,error,failed_op,variant,revision,count;
    uint8_t address[6];
    BtPeer peer[32];
};
static void bt_fail(BtRadio *r,unsigned error){
    r->failed_op=r->opcode;r->state=BT_FAILED;r->error=error;r->opcode=0;
    r->change(r);
}
static int bt_command(BtRadio *r,unsigned op,const uint8_t *arg,unsigned n){
    uint8_t packet[258];
    if(r->opcode||n>255)return 0;
    packet[0]=op;packet[1]=op>>8;packet[2]=n;
    if(n)__builtin_memcpy(packet+3,arg,n);
    r->opcode=op;
    if(r->send(r,packet,n+3))return 1;
    bt_fail(r,256);return 0;
}
static inline int bt_scan(BtRadio *r){
    if(r->opcode)return 0;
    if(r->state==BT_SCANNING)return bt_command(r,0x200c,(uint8_t[]){0,0},2);
    if(r->state!=BT_READY)return 0;
    r->count=0;
    // Active discovery requests scan responses, where many peers put their name.
    return bt_command(r,0x200b,(uint8_t[]){1,0x40,0,0x30,0,0,0},7);
}
static void bt_advertisements(BtRadio *r,const uint8_t *p,unsigned n){
    if(n<2||p[0]!=2||r->state!=BT_SCANNING)return;
    unsigned left=p[1];p+=2;n-=2;
    while(left--&&n>=10){
        unsigned len=p[8],i=0;
        if(len>31||len+10>n)return;
        for(;i<r->count;i++)if(r->peer[i].type==p[1]&&!__builtin_memcmp(r->peer[i].address,p+2,6))break;
        if(i<sizeof r->peer/sizeof *r->peer){
            BtPeer *a=r->peer+i;
            if(i==r->count){
                r->count++;*a=(BtPeer){.type=p[1]};
                __builtin_memcpy(a->address,p+2,6);
            }
            a->rssi=(int8_t)p[9+len];
            for(unsigned off=0;off<len;){
                const uint8_t *v=p+9+off;
                if(!*v||*v>=len-off)break;
                if(v[1]==9||(v[1]==8&&!a->name[0])){
                    unsigned j=0;
                    for(;j+1<*v&&j+1<sizeof a->name;j++)a->name[j]=v[j+2]>=32&&v[j+2]<127?v[j+2]:'?';
                    a->name[j]=0;
                }
                off+=1+*v;
            }
            r->change(r);
        }
        p+=10+len;n-=10+len;
    }
}
static void bt_event(BtRadio *r,unsigned event,const uint8_t *p,unsigned n){
    if(event==0x3e){bt_advertisements(r,p,n);return;}
    if(event==0x10){bt_fail(r,257);return;}
    if(event==15&&n>=4&&p[0]&&r->opcode==(p[2]|((unsigned)p[3]<<8))){bt_fail(r,p[0]);return;}
    if(event!=14||n<4||!r->opcode||r->opcode!=(p[1]|((unsigned)p[2]<<8)))return;
    unsigned op=r->opcode,credits=p[0];r->opcode=0;
    p+=3;n-=3;
    if(*p||!credits){bt_fail(r,*p?*p:258);return;}
    switch(op){
    case 0xfc05: // Intel legacy version, operational or RAM bootloader.
        if(n!=10||p[1]!=0x37)break;
        r->variant=p[2];
        if(p[4]==6){bt_command(r,0xfc0d,NULL,0);return;}
        if(p[4]!=0x23)break;
        bt_command(r,0x0c03,NULL,0);return;
    case 0xfc0d:
        if(n<6)break;
        r->revision=p[4]|(p[5]<<8);r->state=BT_FIRMWARE;r->change(r);return;
    case 0x0c03:bt_command(r,0x1009,NULL,0);return;
    case 0x1009:
        if(n!=7)break;
        __builtin_memcpy(r->address,p+1,6);
        bt_command(r,0x0c01,(uint8_t[]){0xff,0xff,0xfb,0xff,7,0xf8,0xbf,0x3d},8);return;
    case 0x0c01:bt_command(r,0x2001,(uint8_t[]){2,0,0,0,0,0,0,0},8);return;
    case 0x2001:r->state=BT_READY;r->change(r);return;
    case 0x200b:bt_command(r,0x200c,(uint8_t[]){1,1},2);return;
    case 0x200c:r->state=r->state==BT_READY?BT_SCANNING:BT_READY;r->change(r);return;
    }
    bt_fail(r,259);
}
static inline const char *bt_status(const BtRadio *r){
    if(r->state==BT_FAILED)return "HCI error";
    if(r->state==BT_LOADING)return "Loading firmware";
    if(r->opcode)return "Starting";
    if(r->state==BT_FIRMWARE)return "Needs firmware";
    if(r->state==BT_SCANNING)return "Scanning";
    return r->state==BT_READY?"Ready":"Starting";
}
