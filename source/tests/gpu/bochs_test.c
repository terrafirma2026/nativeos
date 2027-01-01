// Synthetic QEMU register page. No privileged I/O or real video memory.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../display/frame.h"

typedef struct {
    uint32_t key,id,class_rev,bar[3];
    int assigned;
    uint64_t length[3];
} Device;
typedef struct {
    uint8_t spare[0x500];
    uint16_t dispi[128];
    uint32_t ext[2];
    uint8_t pad[4096-0x608];
} Registers;
static _Alignas(4096) Registers hw;
static struct {int root;} policy={1};
static int uc=1,decode=2;
static unsigned pci_read(uint32_t key,unsigned offset){
    assert(key==0x80001000&&offset==4);
    return decode;
}
static uint64_t pci_base(const Device *d,unsigned bar){
    return bar==2?(uintptr_t)&hw:d->bar[0]&~15u;
}
static int display_mapping(uint64_t base,uint64_t length,int registers){
    return policy.root&&(registers?(uc&&base==(uintptr_t)&hw&&length==sizeof hw):
                         (base==0xc0000000&&length<=8<<20));
}
#include "drivers/gpu/bochs.h"

static void rejected(Device *d){
    Registers before=hw;
    uint64_t offset=0;
    assert(!bochs_start(d,&offset)&&!offset);
    assert(!bochs_present(1));
    assert(!memcmp(&before,&hw,sizeof hw));
}

int main(void){
    Device d={.key=0x80001000,.id=0x11111234,.class_rev=0x03000002,.assigned=1,
              .bar={0xc0000008,0,0xd0000000},.length={16<<20,0,4096}};
    screen=(Display){(void *)(uintptr_t)0xc0000000,1280,720,1344,0};
    hw=(Registers){.dispi={0xb0c5,1280,720,32,0x41,0,1344,3120,0,0,256},
                   .ext={8,0x1e1e1e1e}};
    Registers before=hw;
    uint64_t offset=0;
    assert(!bochs_present(0)&&bochs_start(&d,&offset));
    assert(offset==1344*720*4&&!memcmp(&before,&hw,sizeof hw));
    assert(bochs_present(1)&&hw.dispi[9]==720);
    assert(!bochs_present(2)&&hw.dispi[9]==720);
    assert(bochs_present(0)&&!memcmp(&before,&hw,sizeof hw));
    puts("PASS Bochs read-only probe, padded pitch and scanout of both pages");

    // Reject a partial BAR, an untrusted mapping and a mode change.
    d.assigned=0;rejected(&d);d.assigned=1;
    d.id++;rejected(&d);d.id--;
    d.bar[2]|=1;rejected(&d);d.bar[2]--;
    d.length[2]--;rejected(&d);d.length[2]++;
    d.length[0]>>=1;rejected(&d);d.length[0]<<=1;
    screen.pixels++;rejected(&d);screen.pixels--;
    screen.red_first=1;rejected(&d);screen.red_first=0;
    uc=0;rejected(&d);uc=1;
    decode=0;rejected(&d);decode=2;
    policy.root=0;rejected(&d);policy.root=1;
    hw.ext[1]=0xbebebebe;rejected(&d);hw=before;
    hw.ext[0]=0;rejected(&d);hw=before;
    const unsigned bad[][2]={{0,0xffff},{1,1024},{2,768},{3,24},{4,1},{4,0x43},
                             {6,1280},{7,1439},{8,1},{9,1},{10,118}};
    for(unsigned i=0;i<sizeof bad/sizeof bad[0];i++){
        hw.dispi[bad[i][0]]=bad[i][1];rejected(&d);hw=before;
    }
    // Exactly two visible pages in an 8 MiB BAR on pre-extension VGA.
    d.class_rev=0x03000001;d.length[0]=8<<20;
    hw.ext[0]=hw.ext[1]=0;
    hw.dispi[1]=screen.width=1024;
    hw.dispi[2]=screen.height=1024;
    hw.dispi[6]=screen.pitch=1024;
    hw.dispi[7]=2048;hw.dispi[10]=128;
    assert(bochs_start(&d,&offset)&&offset==4194304);
    assert(bochs_present(1)&&hw.dispi[9]==1024&&bochs_present(0));
    puts("PASS Bochs BAR, decode, MMIO, endian, offsets, mode and VRAM limits");
}
