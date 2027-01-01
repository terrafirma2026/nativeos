// Select one data volume per USB disk. Both filesystem engines receive a
// zero-based slice, never the partition table or an adjacent EFI partition.
extern uint32_t usb_capacity(unsigned);
extern int usb_can_write(unsigned);
extern int usb_store(unsigned,uint32_t,unsigned,const uint8_t*);
extern int usb_flush(unsigned);
typedef struct {uint32_t base,count; unsigned rw,dirty,failed,nt,flags;} Slice;
static Slice media[USB_MOUNTS];
#include "disk.h"
static int select_slice(unsigned i,uint32_t start,uint32_t size){
    uint8_t b[512];
    if(!size||!usb_blocks(i,start,1,b)||b[510]!=85||b[511]!=170)return 0;
    int nt=!memcmp(b+3,"NTFS    ",8),ex=!memcmp(b+3,"EXFAT   ",8);
#ifdef NATIVE_FAT_ONLY
    if(nt)return 0;
#endif
    uint64_t sectors;
    unsigned safe=1;
    if(ex){
        sectors=u64le(b+72);
        if(b[108]!=9||b[109]>16)return 0;
        safe=!(b[106]&0x0e)&&b[110]==1;
    }else{
        if(b[11]||b[12]!=2||!b[13])return 0;
        if(nt){
            sectors=u64le(b+40);
            if(!sectors||sectors>size)return 0;
            if(sectors<size)sectors++; // NTFS normally excludes the backup VBR
        }else{
            if((b[13]&(b[13]-1))||!b[16]||b[16]>2||(!b[14]&&!b[15]))return 0;
            sectors=b[19]|b[20]<<8;
            if(!sectors)sectors=u32le(b+32);
        }
    }
    if(!sectors||sectors>size)return 0;
    media[i]=(Slice){.base=start,.count=sectors,.rw=safe&&usb_can_write(i),.nt=nt,.flags=ex?b[106]:0};
    return 1;
}
static int slice_find(unsigned i){
    uint32_t cap=usb_capacity(i),lo[128],hi[128],n=0,candidate=0;
    uint8_t b[512];
    if(!cap||!usb_blocks(i,0,1,b)||b[510]!=85||b[511]!=170)return 0;
    if(b[450]==0xee&&u32le(b+454)==1){
        if(!usb_blocks(i,1,1,b)||memcmp(b,"EFI PART",8)||u64le(b+24)!=1||
           u64le(b+32)!=cap-1||u64le(b+72)!=2||u32le(b+84)!=128)return 0;
        unsigned len=u32le(b+12),entries=u32le(b+80),crc=u32le(b+16),table=u32le(b+88);
        uint64_t first=u64le(b+40),last=u64le(b+48);
        if(len<92||len>512||gpt_checksum(b,len)!=crc||!entries||entries>128||
           first<2+(entries+3)/4||first>last||last+(entries+3)/4>=cap-1||last>=cap)return 0;
        crc=~0u;
        for(unsigned j=0;j<entries;j++){
            if(!(j%4)){
                if(!usb_blocks(i,2+j/4,1,b))return 0;
                crc=crc_feed(crc,b,entries-j>=4?512:128*(entries-j));
            }
            uint8_t *p=b+128*(j%4);
            if(!u64le(p)&&!u64le(p+8))continue;
            uint64_t a=u64le(p+32),z=u64le(p+40);
            if(a<first||z<a||z>last)return 0;
            lo[n]=a;hi[n]=z;
            // Microsoft Basic Data only. Honor hidden, read-only and no-automount.
            if(!candidate&&u64le(p)==UINT64_C(0x4433b9e5ebd0a0a2)&&
               u64le(p+8)==UINT64_C(0xc79926b7b668c087)&&!(p[55]&0xd0))candidate=n+1;
            n++;
        }
        if(~crc!=table)return 0;
    }else{
        if(!memcmp(b+3,"EXFAT   ",8)||!memcmp(b+3,"NTFS    ",8)||
           ((!b[11]&&b[12]==2)&&b[13]&&b[16]&&(b[14]||b[15])&&
            (!memcmp(b+54,"FAT",3)||!memcmp(b+82,"FAT",3))))return select_slice(i,0,cap);
        for(unsigned j=0;j<4;j++){
            uint8_t *p=b+446+16*j;
            unsigned t=p[4];
            if(!t)continue;
            uint32_t a=u32le(p+8),sz=u32le(p+12);
            if(!a||a>=cap||!sz||sz>cap-a||(p[0]&127)||t==0xee)return 0;
            lo[n]=a;hi[n]=a+sz-1;
            if(!candidate&&(t==1||t==4||t==6||t==7||t==11||t==12||t==14))candidate=n+1;
            n++;
        }
    }
    if(!candidate)return 0;
    for(unsigned j=0;j<n;j++)for(unsigned k=0;k<j;k++)
        if(lo[j]<=hi[k]&&lo[k]<=hi[j])return 0;
    unsigned k=candidate-1;
    return select_slice(i,lo[k],hi[k]-lo[k]+1);
}
unsigned usb_writable(unsigned i){return i<USB_MOUNTS&&usb_ready[i]&&media[i].rw;}
const char *usb_readonly_reason(unsigned i){
    Slice *m=media+i;
    if(m->failed)return "I/O or sync failure";
    if(m->flags&4)return "media failure flag";
    if(m->flags&2)return "dirty exFAT";
    if(m->flags&8)return "clear-to-zero pending";
    if(!usb_can_write(i))return "device";
    return m->nt?"NTFS flags, hibernation or log":"unsupported layout";
}
static int slice_fail(Slice *m){m->rw=0;m->failed=1;return 0;}
int slice_io(unsigned i,int write,uint32_t s,unsigned n,uint8_t *buf){
    if(i>=USB_MOUNTS||!usb_present[i])return 0;
    Slice *m=media+i;
    if(m->failed||!n||s>=m->count||n>m->count-s)return 0;
    if(!write)return usb_blocks(i,m->base+s,n,buf)||slice_fail(m);
    if(!m->rw)return 0;
    m->dirty=1;
    return usb_store(i,m->base+s,n,buf)||slice_fail(m);
}
int slice_sync(unsigned i){
    Slice *m=media+i;
    if(!usb_present[i]||m->failed)return 0;
    if(m->dirty&&!usb_flush(i))return slice_fail(m);
    m->dirty=0;
    return 1;
}
