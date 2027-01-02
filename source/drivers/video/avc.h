#pragma once
#include <stdint.h>
// A self-contained Annex B access unit. Only progressive baseline, one
// IDR slice, CAVLC and POC type 2. No reference frames survive a request.
typedef struct {
    unsigned width,height,frame_bits,refs;
    int initial_qp,qp,chroma,alpha,beta;
    unsigned control,deblock,intra,offset,length,header_bits;
} AvcPicture;
typedef struct {
    const uint8_t *p;
    unsigned length,pos,bit,zeros,failed;
} AvcBits;
static unsigned avc_bits(AvcBits *s,unsigned n){
    unsigned v=0;
    while(n--){
        if(!s->bit&&s->zeros==2&&s->pos<s->length&&s->p[s->pos]==3){
            s->pos++;s->zeros=0;
            if(s->pos<s->length&&s->p[s->pos]>3)s->failed=1;
        }
        if(s->pos>=s->length||s->failed){s->failed=1;return 0;}
        unsigned c=s->p[s->pos];
        v=(v<<1)|((c>>(7-s->bit))&1);
        if(++s->bit==8){
            s->bit=0;s->pos++;
            s->zeros=c?0:s->zeros+1;
        }
    }
    return v;
}
static unsigned avc_ue(AvcBits *s){
    unsigned n=0;
    while(!avc_bits(s,1)){
        if(s->failed||++n>16){s->failed=1;return 0;}
    }
    return ((1u<<n)-1)+avc_bits(s,n);
}
static int avc_se(AvcBits *s){
    int n=avc_ue(s);
    return n&1?(n+1)/2:-n/2;
}
static int avc_sps(AvcBits *s,AvcPicture *a){
    if(avc_bits(s,8)!=66)return 0;
    avc_bits(s,16); // constraint flags and level
    if(avc_ue(s))return 0;
    a->frame_bits=4+avc_ue(s);
    if(a->frame_bits>16||avc_ue(s)!=2)return 0;
    a->refs=avc_ue(s);
    if(a->refs>16||avc_bits(s,1))return 0;
    a->width=16*(1+avc_ue(s));
    a->height=16*(1+avc_ue(s));
    if(a->width>4096||a->height>4096||!avc_bits(s,1)||!avc_bits(s,1))return 0;
    // Progressive 4:2:0 uses two luma lines per crop unit. Accept bottom
    // padding within the last macroblock row, keeping visible dimensions.
    if(avc_bits(s,1)){
        if(avc_ue(s)||avc_ue(s)||avc_ue(s))return 0;
        unsigned bottom=avc_ue(s);
        if(bottom>7)return 0;
        a->height-=2*bottom;
    }
    return !s->failed;
}
static int avc_pps(AvcBits *s,AvcPicture *a){
    if(avc_ue(s)||avc_ue(s)||avc_bits(s,2)||avc_ue(s)||
       avc_ue(s)>31||avc_ue(s)>31||avc_bits(s,3))return 0;
    a->initial_qp=26+avc_se(s);
    if(avc_se(s))return 0;
    a->chroma=avc_se(s);
    a->control=avc_bits(s,1);
    a->intra=avc_bits(s,1);
    return !avc_bits(s,1)&&avc_bits(s,1)&&!s->failed&&
           a->initial_qp>=0&&a->initial_qp<=51&&a->chroma>=-12&&a->chroma<=12;
}
static int avc_idr(AvcBits *s,AvcPicture *a){
    if(avc_ue(s))return 0;
    unsigned type=avc_ue(s);
    if((type!=2&&type!=7)||avc_ue(s)||avc_bits(s,a->frame_bits)||avc_ue(s)>65535)return 0;
    avc_bits(s,1);
    if(avc_bits(s,1))return 0;
    a->qp=a->initial_qp+avc_se(s);
    if(a->control)a->deblock=avc_ue(s);
    if(a->control&&a->deblock!=1){a->alpha=avc_se(s);a->beta=avc_se(s);}
    a->header_bits=8+s->pos*8+s->bit;
    return !s->failed&&s->pos<s->length&&a->qp>=0&&a->qp<=51&&a->deblock<=2&&
           a->alpha>=-6&&a->alpha<=6&&a->beta>=-6&&a->beta<=6;
}
static unsigned avc_prefix(const uint8_t *p,unsigned n,unsigned i){
    // Search for the final 01 byte eight at a time without reading past n.
    const uint64_t ones=UINT64_C(0x0101010101010101);
    for(i+=2;i<n;){
        if(n-i>=8){
            uint64_t bytes;
            __builtin_memcpy(&bytes,p+i,8);
            bytes^=ones;
            if(!((bytes-ones)&~bytes&(ones<<7))){i+=8;continue;}
        }
        if(p[i]==1&&!p[i-1]&&!p[i-2])return i-2;
        i++;
    }
    return n;
}
static unsigned avc_payload_end(const uint8_t *p,unsigned end){
    while(end&&p[end-1]==0)end--;
    return end;
}
static int avc_picture(const uint8_t *p,unsigned n,AvcPicture *out){
    if(!p||!out||!n||n>4*1024*1024)return 0;
    AvcPicture a={0};
    unsigned off=avc_prefix(p,n,0),phase=0;
    if(off>1||(off&&p[0]))return 0;
    while(off<n){
        unsigned start=off+3;
        if(start>=n||p[start]&128)return 0;
        off=avc_prefix(p,n,start+1);
        unsigned end=avc_payload_end(p,off);
        if(end<=start+1)return 0;
        unsigned type=p[start]&31;
        if(type==6||type==9||type==12)continue;
        if(!(p[start]&96))return 0;
        AvcBits s={.p=p+start+1,.length=end-start-1};
        if(type==7&&!phase&&avc_sps(&s,&a))phase=1;
        else if(type==8&&phase==1&&avc_pps(&s,&a))phase=2;
        else if(type==5&&phase==2&&avc_idr(&s,&a)){
            phase=3;a.offset=start;a.length=end-start;
        }else return 0;
    }
    if(phase!=3)return 0;
    *out=a;
    return 1;
}

// Extend an IDR header parse across consecutive fragments. Check the
// previous two bytes too, in case a start code crosses the boundary.
typedef struct { AvcPicture picture; unsigned checked; } AvcScan;
static inline void avc_fragment(AvcScan *s,const uint8_t *data,unsigned start,unsigned end){
    if(!start){
        AvcPicture *a=&s->picture;
        s->checked=avc_picture(data,end,a)&&a->offset+a->length==avc_payload_end(data,end)?end:0;
    }else if(start==s->checked){
        s->checked=avc_prefix(data,end,start-2)==end?end:0;
    }
}
static inline int avc_finish(const AvcScan *s,const uint8_t *data,unsigned n,AvcPicture *a){
    // Reordering, split headers or another NAL require a complete parse.
    if(!n||s->checked!=n)return avc_picture(data,n,a);
    *a=s->picture;
    a->length=avc_payload_end(data,n)-a->offset;
    return 1;
}
