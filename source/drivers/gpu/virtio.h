// Modern virtio-vga, 2D resource on scanout 0. The compositor draws directly
// into guest backing. Only a fenced flush releases it for the next frame.
#include "../pci/virtio.h"
enum { VG_INFO=0x100,VG_CREATE=0x101,VG_SCANOUT=0x103,VG_FLUSH=0x104,
       VG_TRANSFER=0x105,VG_ATTACH=0x106,VG_OK=0x1100,VG_DISPLAY=0x1101,VG_DEPTH=8 };
typedef struct {uint32_t type,flags;uint64_t fence;uint32_t context,pad;} VgHeader;
typedef struct {
    VRing ring;
    struct {VgHeader h;uint32_t words[8];} req;
    struct {VgHeader h;struct {Damage rect;uint32_t enabled,flags;} heads[16];} reply;
} VgControl;
_Static_assert(sizeof(VgHeader)==24&&sizeof(((VgControl*)0)->reply)==408,"VirtIO GPU ABI");
static struct {
    Device *device;
    volatile VCommon *common;
    VQueue q;
    VgControl *ctl;
    GpuSurface boot;
    IoWork work;
    IoEdge edge;
    unsigned irq,command;
    uint64_t fence,seen;
    Damage rect;
    int visible;
} vg;

static void vg_send(unsigned type,const void *body,unsigned bytes){
    VgControl *m=vg.ctl;
    VRing *r=&m->ring;
    m->req.h=(VgHeader){.type=type,.flags=1,.fence=++vg.fence};
    if(bytes)__builtin_memcpy(m->req.words,body,bytes);
    r->desc[0]=(VDesc){(UINTN)&m->req,sizeof(VgHeader)+bytes,1,1};
    r->desc[1]=(VDesc){(UINTN)&m->reply,type==VG_INFO?sizeof m->reply:sizeof(VgHeader),2,0};
    r->ids[vg.q.tail%VG_DEPTH]=0;
    vg.seen=gpu_irqs;
    dma_release();
    r->avail=++vg.q.tail;
    vq_notify(&vg.q,0);
}
static int vg_response(void *ctx,Engine *e){
    (void)ctx;
    VgControl *m=vg.ctl;
    if(!engine_event(e,&vg.seen,gpu_irqs,gpu.flip.end)){
        io_watch(&vg.edge,&gpu_irqs,vg.seen);
        return IO_PENDING;
    }
    uint16_t ready=m->ring.used-vg.q.head;
    if(!ready){
        if(channel_expired(&gpu.flip,e->now))return IO_FAILED;
        channel_due(&gpu.flip,e);
        io_watch(&vg.edge,&gpu_irqs,vg.seen);
        return IO_PENDING;
    }
    dma_acquire();
    VUsed used=m->ring.done[vg.q.head++%VG_DEPTH];
    int info=m->req.h.type==VG_INFO;
    VgHeader h=m->reply.h;
    if(ready!=1||used.id||used.bytes!=(info?sizeof m->reply:sizeof h)||
       h.type!=(info?VG_DISPLAY:VG_OK)||!(h.flags&1)||h.fence!=vg.fence)return IO_FAILED;
    return IO_DONE;
}
static int vg_setup(unsigned type,const void *body,unsigned bytes){
    gpu.pending=channel_begin(&gpu.flip,channel_deadline(ticks(),ticks_ms(500)));
    vg_send(type,body,bytes);
    if(io_await(vg_response,NULL,&vg)!=IO_DONE)return 0;
    channel_retire(&gpu.flip,gpu.pending);gpu.pending=0;
    return 1;
}
static void vg_stop(void){
    // Unpublish before releasing any page. A late completion must not
    // advance a new queue or reach the original firmware surface.
    Device *d=vg.device;
    vg.common->status=0;
    pci_write16(d->key,4,vg.command&~4u);
    int idle=!vg.common->status&&!(pci_read(d->key,4)&4);
    if(!irq_stop(d,&vg.irq,NULL))idle=0;
    if(idle){
        if(gpu.kind==GPU_VIRTIO)pages_put((UINTN)gpu_fb[0].mode.pixels);
        pages_put((UINTN)vg.ctl);
    }
    channel_quiesce(&gpu.flip);gpu.pending=0;
    gpu.device=NULL;gpu.kind=GPU_LINEAR;
    gpu_fb[0]=vg.boot;
    screen=outputs.heads[0].fb=vg.boot.mode;
    surface->valid=panel_valid=0;
    gpu_bind((GpuBackend){.name="Linear framebuffer",.begin=gpu_begin,.shutdown=gpu_shutdown});
}
static int vg_next(void *ctx,Engine *e){
    if(gpu.kind!=GPU_VIRTIO)return IO_FAILED;
    int rc=vg_response(ctx,e);
    if(rc==IO_PENDING)return rc;
    if(rc!=IO_DONE){
        gpu.failures++;vg_stop();desk.dirty=1;
        return IO_FAILED;
    }
    unsigned type=vg.ctl->req.h.type;
    if(type==VG_FLUSH){
        channel_retire(&gpu.flip,gpu.pending);
        gpu.pending=0;
#ifdef NATIVE_MULTIBOOT
        if(!gpu.retired)mb_log("VirtIO GPU frame\n");
#endif
        gpu.retired++;
        return IO_DONE;
    }
    struct {Damage rect;uint32_t first,second;} cmd={vg.rect,1,0};
    if(!vg.visible){
        cmd.first=0;cmd.second=1;
        vg_send(VG_SCANOUT,&cmd,sizeof cmd);
        vg.visible=1;
    }else vg_send(VG_FLUSH,&cmd,sizeof cmd);
    channel_due(&gpu.flip,e);
    io_watch(&vg.edge,&gpu_irqs,vg.seen);
    return IO_PENDING;
}
static void vg_present(void){
    if(!frame_work.count||gpu.pending)return;
    // Merge damage once per frame. No command, interrupt or copy per strip.
    int l=screen.width,t=screen.height,r=0,b=0;
    for(unsigned i=0;i<frame_work.count;i++){
        Damage p=surface->dirty[i];
        if(p.x<l)l=p.x;
        if(p.y<t)t=p.y;
        if(p.x+p.w>r)r=p.x+p.w;
        if(p.y+p.h>b)b=p.y+p.h;
    }
    if(l<0)l=0;
    if(t<0)t=0;
    if(r>(int)screen.width)r=screen.width;
    if(b>(int)screen.height)b=screen.height;
    if(r<=l||b<=t)return;
    if(!io_submit(&vg.work,vg_next,NULL,&vg)){
        panel_valid=surface->valid=0;desk.dirty=1;
        return;
    }
    vg.rect=(Damage){l,t,r-l,b-t};
    gpu.pending=channel_begin(&gpu.flip,channel_deadline(ticks(),ticks_ms(500)));
    struct {Damage rect;uint64_t offset;uint32_t id,pad;} cmd={
        vg.rect,4ull*(t*screen.pitch+l),1,0};
    vg_send(VG_TRANSFER,&cmd,sizeof cmd);
}
static void virtio_display_start(void){
    if(!clock_ready||gpu.kind!=GPU_LINEAR||gpu_count!=1||outputs.count>1||screen.red_first)return;
    Device *d=NULL;
    for(Device *p=pci_first(PCI_DISPLAY);p;p=pci_next(p)){
        if(p->id==0x10501af4&&p->class_rev>>8==0x030000&&p->assigned&&p->msix&&
           pci_base(p,0)==(UINTN)screen.pixels){d=p;break;}
    }
    VTransport v={0};
    if(!d||!device_irq_available(d,NULL)||!virtio_caps(d,&v)||v.common->status)return;
    uint64_t bytes=4ull*screen.width*screen.height;
    if(!bytes||bytes>UINT32_MAX||bytes>d->length[0])return;
    VgControl *m=dma_alloc32(d->key,(sizeof *m+4095)/4096,1);
    if(!m)return;
    zero((UINT8 *)m,sizeof *m);
    vg.device=d;vg.ctl=m;vg.q.mem=&m->ring;vg.boot=gpu_fb[0];
    vg.command=pci_read(d->key,4)&65535;
    volatile VCommon *c=vg.common=v.common;
    if(!virtio_agree(c,0))goto fail;
    pci_write16(d->key,4,vg.command|0x406);
    if(!device_msix_start(d,VECTOR_GPU,&vg.irq)||
       !virtio_queue(&v,&vg.q,0,VG_DEPTH))goto fail;
    if(!virtio_ready(c)||!vg_setup(VG_INFO,NULL,0)||!m->reply.heads[0].enabled)goto fail;
    uint32_t create[]={1,2,screen.width,screen.height}; // B8G8R8X8_UNORM
    if(!vg_setup(VG_CREATE,create,sizeof create))goto fail;
    uint32_t *pixels=dma_alloc32(d->key,(bytes+4095)/4096,1);
    if(!pixels)goto fail;
    gpu.kind=GPU_VIRTIO;gpu.device=d;
    gpu_fb[0].mode.pixels=pixels;
    struct {uint32_t id,count;uint64_t addr;uint32_t size,pad;} backing={1,1,(UINTN)pixels,bytes,0};
    if(!vg_setup(VG_ATTACH,&backing,sizeof backing))goto fail;
    gpu_fb[0].bytes=bytes;gpu_fb[0].mode.pitch=screen.width;
    screen=outputs.heads[0].fb=gpu_fb[0].mode;
    surface->valid=panel_valid=0;desk.dirty=1;
    gpu_bind((GpuBackend){.name="VirtIO GPU",.features=GPU_DMA,.begin=gpu_begin,
                          .present=vg_present,.shutdown=vg_stop});
    return;
fail:
    vg_stop();
}
