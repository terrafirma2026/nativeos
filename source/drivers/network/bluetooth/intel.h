#pragma once
// Intel 8265 boot ROM. Transport firmware into controller RAM only.
// Header and payload are sent verbatim by HCI Secure Send (0xfc09).
typedef struct {
    uint8_t *image,*ddc;
    unsigned size,pos,end,ddc_size,ddc_pos,attempted,accepted,booting;
} BtIntel;
static int ibt_next(BtIntel *f,uint8_t *p){
    unsigned type;
    if(f->pos==384)f->pos=388;
    if(f->pos>=f->size)return 0;
    if(f->pos<128){type=0;f->end=128;}
    else if(f->pos<384){type=3;f->end=384;}
    else if(f->pos<644){type=2;f->end=644;}
    else{
        type=1;
        if(f->pos==f->end){
            do{
                if(f->size-f->end<3)return -1;
                unsigned n=3u+f->image[f->end+2];
                if(n>f->size-f->end)return -1;
                f->end+=n;
            }while(f->end&3);
        }
    }
    if(f->end>f->size)return -1;
    unsigned n=f->end-f->pos;
    if(n>252)n=252;
    p[0]=9;p[1]=0xfc;p[2]=n+1;p[3]=type;
    __builtin_memcpy(p+4,f->image+f->pos,n);
    f->pos+=n;
    return n+4;
}
static void ibt_configure(BtRadio *r,BtIntel *f){
    if(f->ddc_pos==f->ddc_size){bt_command(r,0xfc05,NULL,0);return;}
    unsigned n=f->ddc[f->ddc_pos]+1u;
    if(n<3||n>f->ddc_size-f->ddc_pos){bt_fail(r,270);return;}
    bt_command(r,0xfc8b,f->ddc+f->ddc_pos,n);f->ddc_pos+=n;
}
