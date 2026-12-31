// Limine Multiboot2. Both entry points begin with a 32-bit physical pointer.
// No tag is retained after the allocator starts except referenced modules.
#include <stdint.h>
#include <stddef.h>
#include "../../../display/frame.h"
static inline void mb_log(const char *s){
    while(*s)__asm__ volatile("outb %0,$0xe9"::"a"(*s++));
}
static __attribute__((noreturn)) void mb_fail(const char *message){
    mb_log(message);
    for(;;)__asm__ volatile("cli; hlt");
}
static uint32_t mb32(const void *p){uint32_t v;__builtin_memcpy(&v,p,4);return v;}
static uint64_t mb64(const void *p){uint64_t v;__builtin_memcpy(&v,p,8);return v;}
extern char image_end[];
typedef struct {
    const uint8_t *map,*root;
    uint32_t length,stride;
    uint32_t *wall;
    const uint8_t *disk;
    uint8_t *radio,*keys;
    const uint8_t *catalog;
    uint32_t catalog_size;
    uintptr_t start,end;
    uint64_t limit;
    struct {uint64_t first,end;} reserved[10];
    unsigned count,hosted;
} BootInfo;
static BootInfo info;
static inline int mb_range(uint64_t base,uint64_t bytes){
    return bytes&&base<info.limit&&bytes<=info.limit-base;
}
static void mb_reserve(uint64_t start,uint64_t end){
    if(info.count==sizeof info.reserved/sizeof info.reserved[0])mb_fail("Too many boot regions");
    info.reserved[info.count++]=(typeof(info.reserved[0])){start&~4095ULL,(end+4095)&~4095ULL};
}
// Split usable memory at every live boot allocation, independent of placement.
static void mb_memory(void (*add)(uint64_t,uint64_t)){
    uint64_t limit=info.limit;
    for(unsigned i=0;i<info.length;i+=info.stride){
        const uint8_t *p=info.map+i;
        uint64_t a=mb64(p),bytes=mb64(p+8);
        if(mb32(p+16)!=1||a>=limit||bytes>UINT64_MAX-a)continue;
        uint64_t end=a+bytes;
        if(end>limit)end=limit;
        a=(a+4095)&~4095ULL;
        end&=~4095ULL;
        while(a<end){
            uint64_t next=end,skip=a;
            for(unsigned k=0;k<info.count;k++){
                uint64_t l=info.reserved[k].first,h=info.reserved[k].end;
                if(a>=l&&a<h)skip=h;
                if(a<l&&l<next)next=l;
            }
            if(skip>a){a=skip;continue;}
            add(a,(next-a)/4096);
            a=next;
        }
    }
}
static void mb_parse(const uint8_t *mb,unsigned bits){
    // Four-level paging uses the lower canonical half. Without a reported
    // physical width, stay inside the bootstrap identity map.
    info.limit=1ULL<<(bits>47?47:bits<32?32:bits);
    uint32_t total=mb32(mb);
    if(total<16||total>1048576||(total&7)||(uintptr_t)mb>UINT32_MAX-total)mb_fail("Bad boot information");
    info.start=(uintptr_t)mb;info.end=info.start+total;
    mb_reserve(0,(uintptr_t)image_end);
    mb_reserve(info.start,info.end);
    int done=0;
    for(unsigned off=8;off<=total-8;){
        const uint8_t *p=mb+off;
        unsigned type=mb32(p),n=mb32(p+4);
        if(n<8||n>total-off)mb_fail("Bad boot tag");
        off+=(n+7)&~7u;
        if(!type){done=n==8&&off==total;break;}
        if(type==1&&n==15&&mb32(p+8)==0x74736f68&&p[12]=='e'&&p[13]=='d'&&!p[14])
            info.hosted=1;
        if(type==3&&n>=17){
            unsigned a=mb32(p+8),b=mb32(p+12);
            if(!a||b<=a)mb_fail("Bad module");
            mb_reserve(a,b);
            if(n==21&&mb32(p+16)==0x6c6c6177&&!p[20]&&b-a==1920*1080*4)
                info.wall=(void*)(uintptr_t)a;
            if(n==21&&mb32(p+16)==0x6b736964&&!p[20]){
                if(info.disk||b-a!=72)mb_fail("Invalid disk binding");
                info.disk=(const void *)(uintptr_t)a;
            }
            if(n==20&&mb32(p+16)==0x007a7571&&b-a==1322980)
                info.radio=(void *)(uintptr_t)a;
            if(n==21&&mb32(p+16)==0x7379656b&&!p[20]&&b-a==64)
                info.keys=(void *)(uintptr_t)a;
            if(n==20&&mb32(p+16)==0x00746163){
                info.catalog=(void*)(uintptr_t)a;info.catalog_size=b-a;
            }
        }
        if(type==6&&n>=16){
            unsigned step=mb32(p+8);
            if(info.map||step<24||(n-16)%step)mb_fail("Bad RAM map");
            info.map=p+16;info.length=n-16;info.stride=step;
        }
        if(type==8&&n>=38&&p[29]==1&&p[28]==32&&p[33]==8&&p[34]==8&&p[35]==8&&p[37]==8&&
           ((p[32]==16&&!p[36])||(!p[32]&&p[36]==16))){
            uint64_t addr=mb64(p+8),bytes=(uint64_t)mb32(p+16)*mb32(p+24);
            if(!addr||!mb_range(addr,bytes)||((addr|mb32(p+16))&3))continue;
            Display fb={(void*)(uintptr_t)addr,mb32(p+20),mb32(p+24),mb32(p+16)/4,!p[32]};
            if(display_geometry(fb.width,fb.height,fb.pitch,bytes))screen=fb;
        }
        if((type==14&&n>=28&&!info.root&&p[23]<2)||(type==15&&n>=44))info.root=p+8;
        if(type==18)mb_fail("Boot services still active");
    }
    if(!done||!screen.pixels||!info.map||!info.length)mb_fail("Need 32-bit RGB and memory map");
    mb_reserve((uintptr_t)screen.pixels,(uintptr_t)screen.pixels+(uint64_t)screen.pitch*screen.height*4);
    if(info.wall&&screen.red_first)for(unsigned i=0;i<1920*1080;i++)
        info.wall[i]=display_color(info.wall[i]&0xffffff);
}
