#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
typedef uint8_t UINT8;
typedef uint16_t UINT16;
typedef uint64_t UINT64;
typedef uintptr_t UINTN;
typedef struct {unsigned key,id,class_rev,bar[1],assigned,length[1];} Device;
#include "drivers/network/wifi/quz/channels.h"
static struct {volatile UINT8 *regs;const char *status;} wifi;
static unsigned subsystem=0x42a48086;
static unsigned cmd,rf=0x108110,type;
static const int *mapping_types;
enum {MT_UC};
static UINT64 pci_base(Device *d,unsigned i){return 0x600113c000ULL;}
static unsigned span_type(const int *m,UINT64 base,unsigned n){assert(base==0x600113c000ULL&&n==16384);return type;}
static unsigned pci_read(unsigned k,unsigned r){return r==44?subsystem:r==0?0xa0f08086:r==4?cmd:0;}
static void pci_write16(unsigned k,unsigned r,unsigned v){assert(r==4&&!(v&4));cmd=v;}
static unsigned mm32(volatile UINT8 *p,unsigned r){assert(cmd==2);return r==0x28?0x351:rf;}
#include "drivers/network/wifi/quz/probe.h"
int main(void){
    Device d={.id=0xa0f08086,.class_rev=0x02800020,.assigned=1,.length={16384}};
    subsystem^=1;assert(!quz_probe(&d)&&!cmd);subsystem^=1;
    type=1;assert(!quz_probe(&d)&&!cmd);
    type=MT_UC;rf=0;assert(!quz_probe(&d)&&!cmd);
    cmd=4;assert(!quz_probe(&d)&&cmd==4);
    cmd=0;rf=0x108110;assert(quz_probe(&d)&&cmd==2&&wifi.regs==(void *)0x600113c000ULL);
    puts("PASS Dell 3511 QuZ 64-bit BAR, initial command zero, no bus master, reject bad mapping and RF");
}
