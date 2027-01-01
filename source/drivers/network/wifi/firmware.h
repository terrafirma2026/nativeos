// Intel 8265 API 36 TLV container. The CPU images precede paging data.
// Bounds checks here describe the format. Only the pinned digest authorizes DMA.
#ifndef NATIVE_IWL_IMAGE_H
#define NATIVE_IWL_IMAGE_H
#include <stdint.h>
enum { IWL_SIZE=2432528, IWL_SECTIONS=16, IWL_TRANSFER=0x20000 };
typedef struct {uint32_t address,length; const uint8_t *bytes;} IwlSection;
typedef struct {IwlSection part[2][IWL_SECTIONS];unsigned count[2],paging;} IwlImage;
typedef struct {IwlImage runtime,init;uint32_t phy,dqa,quota_v2,dynamic_quota;const uint8_t *calib[2];IwlSection css,pages;uint32_t paged;} IwlBundle;
// The service DMA uses a different SRAM bank for this 96 KiB window.
// Never let one transfer cross a bank boundary.
static unsigned iwl_chunk_size(uint32_t address,unsigned left){
    unsigned size=left>IWL_TRANSFER?IWL_TRANSFER:left;
    if(address<0x58000){
        unsigned boundary=address<0x40000?0x40000:0x58000;
        if(size>boundary-address)size=boundary-address;
    }
    return size;
}
static uint32_t iwl_le(const uint8_t *p){
    return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static int iwl_parse(IwlBundle *out,const uint8_t *b,unsigned size){
    *out=(IwlBundle){0};
    if(size<88||size>IWL_SIZE||iwl_le(b)||iwl_le(b+4)!=0x0a4c5749||iwl_le(b+72)!=36)return 0;
    unsigned cpu[2]={0},dual=0;
    for(unsigned pos=88;pos<size;){
        if(size-pos<8)return 0;
        unsigned type=iwl_le(b+pos),len=iwl_le(b+pos+4);
        pos+=8;
        if(len>size-pos||((len+3)&~3u)>size-pos)return 0;
        const uint8_t *p=b+pos;pos+=(len+3)&~3u;
        if(type==32&&len==4)out->paged=iwl_le(p);
        if(type==22&&len==12&&iwl_le(p)<2)out->calib[iwl_le(p)]=p+4;
        if(type==29&&len==8&&iwl_le(p)==1)out->quota_v2=(iwl_le(p+4)>>6)&1;
        if(type==30&&len==8&&iwl_le(p)==1)out->dynamic_quota=(iwl_le(p+4)>>12)&1;
        if(type==30&&len==8&&!iwl_le(p))out->dqa|=(iwl_le(p+4)>>12)&1;
        if(type==23){if(len!=4)return 0;out->phy=iwl_le(p);}
        if(type==27){if(len!=4||iwl_le(p)!=2)return 0;dual=1;}
        if(type!=19&&type!=20)continue;
        if(len<4)return 0;
        unsigned addr=iwl_le(p),index=type-19;
        IwlImage *image=index?&out->init:&out->runtime;
        if(image->paging){
            if(!index){
                IwlSection *s=addr==0x440000?&out->css:addr==0x1000000?&out->pages:0;
                if(!s||s->length||len==4)return 0;
                *s=(IwlSection){addr,len-4,p+4};
            }
            continue;
        }
        if(addr==0xffffcccc){
            if(cpu[index]||!image->count[0])return 0;
            cpu[index]=1;continue;
        }
        if(addr==0xaaaabbbb){
            if(!image->count[1])return 0;
            image->paging=1;continue;
        }
        unsigned c=cpu[index],i=image->count[c];
        if(i>=IWL_SECTIONS||len<=4||addr>UINT32_MAX-(len-4))return 0;
        image->part[c][i]=(IwlSection){addr,len-4,p+4};
        image->count[c]++;
    }
    return dual&&out->runtime.paging&&out->init.paging;
}
#endif
