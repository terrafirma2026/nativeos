// Exercise the ring-0 installed-driver loader without real hardware.
// Driver responses are simulated in nx_call; PCI helpers are local fixtures.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "drivers/modules/policy.h"

typedef uint8_t UINT8;
typedef uint16_t UINT16;
enum { MAX_DEVICES=128, DEVICE_FAILED, DEVICE_DRAINING, DEVICE_RUNNING, DEVICE_READY };
typedef struct {uint32_t key,id,class_rev,assigned,bar[6],length[6],msi,msix;} Device;
typedef struct {unsigned irq,generation,status; const char *driver,*reason;} PciInfo;
static Device devices[MAX_DEVICES];
static Device *reserved;
static int module_reserved(const Device *d){return d==reserved;}
static unsigned device_count,power_pending,controls,spaces,detached,lines;
static struct {int dirty;} desk;
static char *append_text(char *dst,const char *s){strcpy(dst,s);return dst+strlen(s);}
static char *number(char *dst,unsigned n){return dst+sprintf(dst,"%u",n);}
static int same_text(const char *a,const char *b){return !strcmp(a,b);}
static void copy_text(char *a,unsigned n,const char *b){assert(strlen(b)<n);strcpy(a,b);}
static void terminal_line(const char *s){assert(*s&&strlen(s)<=76);lines++;}
static uintptr_t pages_get(unsigned n,int dma){
    assert(n&&!dma);
    void *p=calloc(n,4096);
    assert(p);controls++;
    return (uintptr_t)p;
}
static int pages_put(uintptr_t p){assert(p&&controls);controls--;free((void *)p);return 1;}

static uint32_t config[4];
static unsigned reads,absent_at;
static uint32_t pci_base(Device *d,unsigned bar){return d->bar[bar];}
static uint32_t pci_read(unsigned key,unsigned off){
    Device *d=devices+key;
    if(++reads==absent_at)return UINT32_MAX;
    if(off==0)return d->id;
    if(off==4)return config[0];
    if(off==8)return d->class_rev;
    if(off==12)return config[1];
    if(off==0x2c)return config[2];
    assert(off>=16&&off<=36);
    return d->bar[(off-16)/4];
}
static void pci_write16(unsigned key,unsigned off,uint16_t value){
    Device *d=devices+key;
    assert(d&&off==4);
    config[0]=(config[0]&~65535u)|value;
}
static volatile UINT8 *mapped(Device *d,unsigned bar,unsigned size){
    assert(d->length[bar]>=size);return (volatile UINT8 *)config;
}
static uint32_t mm32(volatile UINT8 *p,unsigned off){return *(volatile uint32_t *)((unsigned char *)p+off);}

// A two-byte fixture represents a driver's profile and behaviour.
enum { GOOD, REJECT, BAD_OP, WRONG_PROFILE, CRASH, RENAMED, SPECIFIC };
#define NATIVE_MODULE_HOST_TEST 1
typedef struct {uint8_t *code,*data,*scratch;} NxSpace;
static int nx_allocate(NxSpace *s,const uint8_t *code,unsigned bytes,unsigned entry,int scratch){
    if(entry==8&&bytes==10){code+=entry;bytes-=entry;entry=0;}
    assert(entry<bytes&&bytes==2&&scratch);
    s->code=calloc(1,2*NX_MAX+4096*scratch);assert(s->code);
    s->data=s->code+NX_MAX;s->scratch=s->data+NX_MAX;
    memcpy(s->code,code,bytes);spaces++;return 1;
}
static void nx_release(NxSpace *s){
    if(!s->code)return;
    assert(spaces);spaces--;free(s->code);
    *s=(NxSpace){0};
}
static NativePciMatch requested;
static NativePciInfo observed,edu_info;
static uint32_t exact;
static uint8_t *edu_scratch;
static int nx_call(NxSpace *s,unsigned entry){
    assert(entry==0||entry==8);
    NativeDriver *r=(NativeDriver *)(s->data+NX_MAIL_OFFSET);
    NativePci *pci=(NativePci *)(r+1);
    assert(!r->magic&&!r->op&&!r->name[0]&&!r->status[0]);
    unsigned mode=s->code[1];
    r->magic=ND_MAGIC;r->abi=ND_ABI;r->profile=s->code[0];
    strcpy(r->name,mode==RENAMED?"v2":"v1");
    if(r->event==ND_IDENTIFY){
        assert(!r->generation&&!r->id&&!r->input);
        assert(pci->match.last==255&&!pci->info.command&&!pci->info.flags);
        if(r->profile==ND_USB)r->value=exact;
        if(r->profile==ND_PCI){pci->match=requested;r->value=exact;}
        if(mode==SPECIFIC)r->value=0xa1318086;
        return 0;
    }
    assert(r->generation&&r->id);
    if(r->event==ND_DETACH){assert(!pci->info.flags&&!pci->info.subsystem);detached++;return 0;}
    if(r->profile==ND_USB){
        NativeUsb *io=(void *)(pci+1);
        assert(r->id==exact&&io->in==129&&io->out==2&&!io->address);
        if(r->event==ND_ATTACH){
            assert(io->config_bytes==9&&s->scratch[1]==2&&io->mask==24);
            io->queue[0]=(NativeUsbRequest){129,0,0,8,10};
            io->queue[1]=(NativeUsbRequest){2,0,1,1,11};
            io->count=2;
        }
        else if(r->event==ND_USB_DONE){
            assert(io->tag==10&&io->completed==129&&!io->result&&r->input==2&&s->scratch[1]==77);
            io->address=2;io->bytes=2;
        }else io->address=3;
        return 0;
    }
    assert(r->event==ND_ATTACH||r->event==ND_REQUEST);
    if(mode==REJECT||mode==CRASH)return 1;
    if(r->profile==ND_PCI){
        observed=pci->info;
        memset(pci,0xff,sizeof(*pci));
    }else if(r->profile==ND_EDU){
        edu_info=pci->info;edu_scratch=s->scratch;
        assert(pci->info.bar_len&&pci->info.dma_lo==(uint32_t)(uintptr_t)s->scratch);
        assert(pci->info.dma_hi==(uint32_t)((uint64_t)(uintptr_t)s->scratch>>32));
        if(r->event==ND_ATTACH)r->state[0]=0x4e440000;
        r->state[0]++;
        strcpy(r->status,"BAR verified");
        return 0;
    }
    if(mode==WRONG_PROFILE)r->profile=ND_SATA;
    if(mode==BAD_OP)r->op=1;
    snprintf(r->status,sizeof r->status,"%u",r->input);
    return 0;
}
static void usb_class_scan(unsigned id){assert(id);}
#include "drivers/modules/runtime.h"

static const char *load(unsigned slot,unsigned profile,unsigned mode){
    uint8_t code[]={profile,mode};
    return module_load(slot,code,sizeof code,0);
}
static void clean(void){
    assert(!controls&&!spaces&&!modules.count&&!modules.locked);
    for(unsigned i=0;i<MAX_DEVICES;i++)assert(!modules.owner[i]&&!modules.slot[i]);
}
static void policy(void){
    NativeDriver r={.magic=ND_MAGIC,.abi=ND_ABI,.event=ND_ATTACH,.profile=ND_EDU,
                    .id=1,.class_rev=2,.generation=5,.name="Test",.op=ND_IDLE};
#define ACCEPT() module_valid(&r,r.event,r.event==ND_IDENTIFY?0:r.profile,1,2,5)
    assert(ACCEPT());r.generation++;assert(!ACCEPT());r.generation--;
    r.op=1;assert(!ACCEPT());r.op=ND_IDLE;
    // Test the wire numbers independently of the current SDK header.
    assert(ND_ABI==1&&ND_DETACH==4);
    r.event=3;assert(!ACCEPT());
    r.event=4;assert(ACCEPT());
    r.profile=0;assert(!ACCEPT());r.profile=ND_EDU;
    r.event=ND_IDENTIFY;assert(ACCEPT());
    r.profile=0;assert(!ACCEPT());r.profile=ND_EDU;
    r.name[1]=1;assert(!ACCEPT());r.name[1]='e';
    memset(r.status,'x',sizeof r.status);assert(!ACCEPT());
#undef ACCEPT
    NativePciMatch f={.last=255};
    assert(module_filter(ND_EDU,0,f)&&!module_filter(ND_PCI,0,f));
    assert(module_filter(ND_PCI,0x12348086,f)&&!module_filter(ND_PCI,0x1234ffff,f));
    f.mask=0xffff00;f.cls=0x0c0500;
    assert(module_filter(ND_PCI,0,f));
    f.first=256;assert(!module_filter(ND_PCI,0,f));
    f.first=0;f.last=256;assert(!module_filter(ND_PCI,0,f));
    f.last=255;f.cls++;assert(!module_filter(ND_PCI,0,f));
    f.mask=UINT32_MAX;assert(!module_filter(ND_PCI,0,f));
}
static void generic(void){
    device_count=4;
    for(unsigned i=0;i<4;i++)
        devices[i]=(Device){.key=i,.id=0x12348086+i,.class_rev=0x0c050000+(i<<8)+i,.msi=64,.msix=80};
    reserved=devices;
    requested=(NativePciMatch){.cls=0x0c0500,.mask=0xffff00,.first=0,.last=3};
    config[0]=0x12340007;config[1]=0x800000;config[2]=0x1234abcd;
    reads=0;absent_at=0;
    exact=devices[0].id;
    load(0,ND_PCI,GOOD);assert(!reads);clean();
    exact=0;
    devices[1].class_rev|=4;
    load(0,ND_PCI,GOOD);
    Module *a=module_get(1);
    assert(a&&a->device==devices+2&&module_owner(devices+2)==a&&a->image.space.code);
    assert(reads==6&&observed.command==7&&observed.status==0x1234);
    assert(observed.subsystem==config[2]&&observed.flags==(ND_PCI_MSI|ND_PCI_MSIX|ND_PCI_SUBSYSTEM));
    assert(a->image.filter.last==3&&a->image.filter.cls==requested.cls);
    load(0,ND_PCI,GOOD);assert(module_get(2)->device==devices+3);
    unsigned gen=a->image.generation;
    exact=devices[3].id;
    load(1,ND_PCI,GOOD);assert(a->image.generation==gen);
    exact=devices[2].id;
    load(1,ND_PCI,BAD_OP);assert(a->image.generation==gen);
    load(1,ND_PCI,GOOD);assert(a->image.generation>gen);
    reads=0;config[1]=0x10000;config[0]=0;
    module_run(1);
    assert(reads==5&&!observed.command&&!observed.status&&!observed.subsystem);
    assert(observed.flags==(ND_PCI_MSI|ND_PCI_MSIX));
    absent_at=reads+5;
    module_run(1);assert(!module_get(1)&&module_get(2));
    reserved=devices+3;reads=0;absent_at=0;
    module_run(2);assert(!reads);clean();
    reserved=NULL;exact=0;requested=(NativePciMatch){.last=255};
    load(0,ND_PCI,GOOD);assert(!reads);
    module_unload(1);clean();
}
static void direct_edu(void){
    device_count=1;
    unsigned bar=0x800000;
    devices[0]=(Device){.key=0,.id=0x11e81234,.class_rev=0x00ff0010,.assigned=1,
                        .bar={bar},.length={1<<20},.msi=0x40};
    config[0]=0x00000001;config[1]=0x00000000;config[2]=0;
    reads=0;absent_at=0;
    load(0,ND_EDU,GOOD);
    Module *m=module_get(1);
    assert(m&&m->image.space.code&&m->device==devices);
    assert((config[0]&2)==2);
    assert(edu_info.address==0&&edu_info.bar_lo==bar&&edu_info.bar_len==1<<20);
    assert((((uint64_t)edu_info.dma_hi<<32)|edu_info.dma_lo)==(uint64_t)(uintptr_t)m->image.space.scratch);
    assert(!strcmp(m->image.status,"BAR verified")&&module_mail(&m->image)->state[0]==0x4e440001);
    assert(!strcmp(load(0,ND_EDU,GOOD),"No free matching device."));
    PciInfo info={0};
    assert(module_inventory(0,&info)&&info.irq==0&&info.status==DEVICE_READY);
    module_run(1);
    assert(module_mail(&m->image)->state[0]==0x4e440002);
    unsigned gen=m->image.generation;
    load(1,ND_EDU,REJECT);
    assert(module_get(1)==m&&m->image.generation==gen&&!strcmp(m->image.status,"BAR verified"));
    load(1,ND_EDU,RENAMED);
    assert(module_get(1)==m&&m->image.generation>gen&&!strcmp(m->image.name,"v2"));
    assert((config[0]&2)==2);
    module_unload(1);
    assert((config[0]&0xffff)==1);clean();
    // Never restore a previous owner's command to a replacement endpoint.
    load(0,ND_EDU,GOOD);
    unsigned calls=detached;
    absent_at=reads+1;
    module_unload(1);
    assert(calls==detached&&!devices[0].assigned&&(config[0]&0xffff)==3);clean();
}
static void sensors(void){
    device_count=2;
    devices[0]=(Device){.id=0xa2b18086,.class_rev=0x11800000,.assigned=1,
                        .bar={0x100000},.length={12}};
    devices[1]=(Device){.key=1,.id=0x29228086,.class_rev=0x01060101,.assigned=1,
                        .bar={[5]=0x200000},.length={[5]=16}};
    uint32_t regs[4]={185,0x80000000,1,0x3f};
    (void)regs;
    // The mock mapped() points at config[]; fill the PCH and AHCI fields there.
    config[0]=185;config[1]=0x80000000;config[2]=1;config[3]=0x3f;
    load(0,ND_PCH,SPECIFIC);clean();
    load(0,ND_PCH,GOOD);load(0,ND_SATA,GOOD);
    Module *p=module_get(1);
    assert(p&&module_get(2));
    assert(!module_get(0)&&!module_get(MAX_DEVICES+1));
    unsigned generation=p->image.generation;
    load(0,ND_PCH,GOOD);load(1,ND_SATA,GOOD);
    load(1,ND_PCH,SPECIFIC);load(1,ND_PCH,REJECT);
    assert(module_get(1)==p&&p->image.generation==generation);
    load(1,ND_PCH,RENAMED);
    assert(!strcmp(p->image.name,"v2")&&p->image.generation>generation&&detached==1);
    module_list();assert(lines>=2);
    module_unload(2);module_unload(1);clean();
}
static void shutdown_all(void){
    device_count=1;
    devices[0]=(Device){.key=0,.id=0x11e81234,.class_rev=0x00ff0010,.assigned=1,
                        .bar={0x800000},.length={1<<20},.msi=0x40};
    config[0]=1;config[1]=0;config[2]=0;
    load(0,ND_EDU,GOOD);
    assert(modules.count==1&&(config[0]&2)==2);
    assert(module_shutdown()==1&&!modules.count);
    assert((config[0]&0xffff)==1);clean();
}
// In-memory storage fixture. Record I/O is the only part under test here.
static unsigned lab_enabled=1,stored;
static uint8_t record[128];
static Device *pci_device(unsigned key){return key<device_count?devices+key:NULL;}
static int ws_ready(void){return 1;}
static void zero(uint8_t *p,unsigned n){memset(p,0,n);}
static void cp(uint8_t *p,const uint8_t *src,unsigned n){memcpy(p,src,n);}
static int firmware_sha256(const uint8_t *p,unsigned n,const uint8_t *d){
    (void)p;(void)n;(void)d;return 1;
}
#include "drivers/modules/installed.h"
void boot_image_sha256(const uint8_t *p,uintptr_t n,uint8_t *d){
    (void)p;(void)n;memset(d,0,32);
}
int ws_driver_scan(uint8_t *slots,unsigned n){
    assert(n);slots[0]=stored!=0;return 1;
}
unsigned ws_driver_read(unsigned id,uint8_t *dst,unsigned cap){
    assert(id==1&&stored<=cap);memcpy(dst,record,stored);return stored;
}
int ws_driver_write(unsigned id,const uint8_t *src,unsigned n){
    assert(id==1&&n<=sizeof record);
    if(n)memcpy(record,src,n);
    stored=n;return 1;
}
static void usb_install(void){
    const uint8_t file[]={'N','X','6','4',8,0,0,128,'N','X','R','1',9,0,0,0,ND_USB,GOOD};
    exact=0x12341d50;
    driver_restore();
    driver_install(file,sizeof file,0);
    assert(stored&&module_get(1)&&module_get(1)->install==1&&usb_class_find(exact));
    module_unload(1);clean();
    assert(!usb_class_find(exact));
    exact++;driver_restore();clean();
    exact--;driver_restore();
    assert(usb_class_find(exact)&&module_get(1)->install==1);
    driver_list();
    driver_uninstall(1);clean();
    assert(!stored&&!usb_class_find(exact));
    exact=0;
}
static void *module_page(void *unused,unsigned n){(void)unused;return n?aligned_alloc(n*4096,n*4096):calloc(1,4096);}
static void module_wake(void *unused){(void)unused;}
static int usb_class_queue(void *owner,unsigned ep,UsbTransfer *r){
    assert(ep==3||ep==4);
    return usb_queue_push(((UsbQueue **)owner)[ep-3],r);
}
static void usb_module(void){
    exact=0;
    load(0,ND_USB,GOOD);clean();
    exact=0x12341d50;
    load(0,ND_USB,GOOD);load(0,ND_USB,GOOD);
    assert(modules.count==1&&!strcmp(module_run(1),"Waiting for USB device."));
    UsbClass *d=usb_class_find(exact);
    uint8_t cfg[]={9,2,9,0,1,1,0,128,50};
    UsbQueue in={0},out={0};
    UsbDispatch returns={0};
    UsbBinding b={.id=exact,.driver=d,.config=cfg,.mask=24,.allocate=module_page,.wake=module_wake,
        .owner=(UsbQueue *[]){&in,&out},
        .endpoint={[4]={.kind=USB_PIPE_BULK},[3]={.kind=USB_PIPE_INTERRUPT,.payload=8}}};
    d->bound=&b;d->event(d,USB_CLASS_ATTACH);
    assert(in.head&&out.head&&out.head->data[0]==2&&b.pending==2);
    assert(!strcmp(module_run(1),"Invalid USB request."));
    in.head->data[1]=77;
    usb_queue_retire(&returns,&in,USB_DEV_COMPLETE,2);
    assert(!usb_dispatch(&returns)&&out.head!=out.tail&&out.tail->data[1]==77);
    module_unload(1);clean();
    assert(!usb_class_find(exact)&&!b.driver);
    usb_queue_retire(&returns,&out,USB_DEV_CANCELLED,0);
    assert(!usb_dispatch(&returns)&&!b.pending);
    usb_jobs_release(&b,free);
    exact=0;
}
int main(void){
    policy();sensors();generic();direct_edu();shutdown_all();usb_module();usb_install();
    puts("PASS NRD1 policy, PCI snapshots, direct EDU, USB install, deferred completion, replacement and shutdown");
    return 0;
}
