// Valhall CSF v10 GPU_CONTROL. Cache operations do not require the
// command-stream microcontroller. Do not reset or interrupt a running GPU.
#include "mali_queue.h"
enum { MALI_FAULT=3, MALI_POWER=1u<<10, MALI_UPDATED=1u<<16, MALI_CLEAN=1u<<17,
       MALI_CONTEXT=1u<<20, MALI_GROUP=1u<<30 };
enum { MALI_IDLE, MALI_UP, MALI_MAP, MALI_UNMAP, MALI_FLUSH, MALI_DOWN,
       MALI_BIND, MALI_UNBIND, MALI_BOOT, MALI_PING, MALI_RUN, MALI_READY, MALI_TERMINATE, MALI_HALT, MALI_STOP, MALI_FENCED };
typedef struct {
    uintptr_t base;
    uint64_t shaders,l2;
    volatile uint64_t due;
    unsigned id,mmu,spaces,irq,mmu_irq,phase,count,coherency;
    MaliVm vm;
    MaliFirmware fw;
    unsigned job_irq,version;
    volatile unsigned event;
    const char *result;
} MaliCsf;
int mali_frames;
unsigned mali_targets;
// Counter registers are two 32-bit reads. A carry between halves
// invalidates the first low word. One retry handles that boundary.
static uint64_t mali_cycles(const MaliCsf *m){
    uintptr_t p=m->base+0x90;
    uint32_t hi=read32(p+4),lo=read32(p),end=read32(p+4);
    if(hi!=end)lo=read32(p);
    return ((uint64_t)end<<32)|lo;
}
static int mali_identify(MaliCsf *m){
    uintptr_t b=m->base;
    unsigned id=read32(b);
    // Arch 10.8, product 7. Keep both revision fields for diagnostics.
    if((id&0xff0f0000)!=0xa8070000)return 0;
    unsigned mmu=read32(b+0x14),va=mmu&255,pa=(mmu>>8)&255,spaces=read32(b+0x18);
    uint64_t shaders=mali_pair(b+0x100),l2=mali_pair(b+0x120);
    if(va<32||va>48||pa<32||pa>48||!(spaces&1)||(spaces>>16)||
       !shaders||shaders==UINT64_MAX||!(l2&1)||l2==UINT64_MAX)return 0;
    m->id=id;m->shaders=shaders;m->l2=l2;m->mmu=mmu;m->spaces=spaces;
    return 1;
}
static int mali_unused(const MaliCsf *m){
    uintptr_t b=m->base;
    if(m->l2!=1||read32(b+0x34)||read32(b+0x700)||read32(b+0x704))return 0;
    // GPU, job and address-space IRQ lines must all be idle.
    if(read32(b+0x28)||read32(b+0x20)||read32(b+0x1008)||read32(b+0x1000)||
       read32(b+0x2008)||read32(b+0x2000))return 0;
    for(unsigned off=0;off<=32;off+=16)
        if(mali_pair(b+0x140+off)||mali_pair(b+0x200+off)||mali_pair(b+0x240+off))return 0;
    for(unsigned bits=m->spaces;bits;bits&=bits-1){
        uintptr_t as=b+0x2400+64*__builtin_ctz(bits);
        if(read32(as+0x28)||mali_pair(as)||(read32(as+0x30)&15)>1)return 0;
    }
    return 1;
}
static MaliVm *mali_vm(MaliCsf *m){return m->fw.vm.root?&m->fw.vm:&m->vm;}
static unsigned mali_expected(unsigned phase){
    if(phase==MALI_MAP||phase==MALI_UNMAP)return MALI_UPDATED;
    if(phase==MALI_BIND||phase==MALI_UNBIND)return MALI_CONTEXT;
    return phase==MALI_FLUSH?MALI_CLEAN:MALI_POWER;
}
static int mali_unroute(MaliCsf *m){
    int ok=gic_route(m->mmu_irq,0);
    if(m->fw.vm.root&&!gic_route(m->job_irq,0))ok=0;
    return gic_route(m->irq,0)&&ok;
}
// Keep the allocation pinned on a fault. The MMU may still own it.
static void mali_finish(MaliCsf *m,const char *error){
    write32(m->base+0x28,0);
    write32(m->base+0x2008,0);
    int csf=m->fw.vm.root!=NULL;
    if(csf){
        write32(m->base+0x1008,0);
        if(error&&m->phase>=MALI_BOOT&&m->phase<MALI_STOP)write32(m->base+0x700,0);
    }
    if(!mali_unroute(m))error="IRQ shutdown failed";
    m->due=0;
    m->event=0;
    if(mali_frames==2)mali_frames=-1;
    else if(mali_frames>0)mali_frames=0;
    int mismatch=0;
    if(!error){
        dma_acquire();
        if(m->fw.queue.pixels)mismatch=!valhall_copied(&m->fw.queue);
        write32(m->base+0x304,m->coherency);
        if(read32(m->base+0x304)!=m->coherency)error="coherency restore failed";
        else if(!mismatch)m->count++;
    }
    m->phase=error?MALI_FENCED:MALI_IDLE;
    m->result=error?error:!csf?"MMU and L2 passed":
              mismatch?"CSF pixel mismatch":m->fw.queue.targets?"Mali stopped":m->fw.queue.pixels?"CSF blit passed":
              m->fw.queue.vm.root?"CSF queue passed":"CSF ping passed";
    if(csf&&!error){
        m->version=m->fw.version;
        mali_fw_drop(&m->fw);
    }
}
// Only the foreground advances the state. Every stage has a one-shot
// deadline and must receive its own completion before the next write.
static void mali_issue(MaliCsf *m,unsigned phase){
    uintptr_t b=m->base;
    unsigned done=mali_expected(phase);
    m->phase=phase;
    m->due=arm_ticks()+(hz+49)/50;
    if(done==MALI_UPDATED||done==MALI_CONTEXT){
        int app=done==MALI_CONTEXT,bind=phase==MALI_MAP||phase==MALI_BIND;
        uintptr_t as=b+(app?0x2440:0x2400);
        MaliVm *vm=app?&m->fw.queue.vm:mali_vm(m);
        if(read32(b+0x700)||read32(b+0x704)||read32(b+0x2000)||
           mali_pair(as)!=(bind?0:(uintptr_t)vm->root)){
            mali_finish(m,"address space ownership changed");return;
        }
        write32(b+0x28,MALI_FAULT);
        write32(b+0x2008,app?0x20003:0x10001);
        if(!mali_as_update(as,bind?vm:NULL))mali_finish(m,"address space update failed");
        return;
    }
    write32(b+0x28,MALI_FAULT|done);
    if(phase==MALI_FLUSH)write32(b+0x30,0x3304); // clean and invalidate L2 and LSC
    else write32(b+(phase==MALI_UP?0x1a0:0x1e0),1);
}
static int mali_interrupt(MaliCsf *m,unsigned id){
    int mmu=id==m->mmu_irq,job=id==m->job_irq;
    uintptr_t bank=m->base+(job?0x1000:mmu?0x2000:0x20);
    unsigned mask=job?(CSF_GLOBAL|1):mmu?0x30003:(MALI_FAULT|MALI_POWER|MALI_CLEAN|CSF_CHANGED);
    unsigned status=read32(bank+12)&mask;
    if(!status)return 0;
    write32(bank+8,0);
    write32(bank+4,status|((status&MALI_POWER)?1u<<9:0));
    // Group 0 and AS1 UPDATE overlap GPU fault and cache bits respectively.
    if(job)status=(status&CSF_GLOBAL)|((status&1)?MALI_GROUP:0);
    if(mmu&&(status&0x20000))status=(status&~0x20000u)|MALI_CONTEXT;
    __atomic_fetch_or(&m->event,status,__ATOMIC_RELEASE);
    return 1;
}
static const char *mali_begin(MaliCsf *m,unsigned key,const uint8_t *data,unsigned size,int job){
    if(m->phase==MALI_FENCED)return m->result;
    if(m->due)return "in progress";
    if(!m->id||!m->irq||!m->mmu_irq||!hz||(data&&!m->job_irq))return "unavailable";
    if(job&&(!data||!(m->spaces&2)))return "AS1 unavailable";
    if(!mali_unused(m))return "busy";
    unsigned bits=m->mmu&255,levels=mali_levels(bits);
    if(data){
        if(job==CSF_JOB_DISPLAY){
            m->fw.queue.targets=arm_mali_views(m->fw.queue.views,key);
            if(!m->fw.queue.targets)return "No eligible scanout";
        }
        if(!csf_sections(&m->fw,data,size,bits,key,job))return "CSF layout or DMA allocation failed";
    }else if(!m->vm.root){
        // One persistent scratch page in the CSF shared window plus its path.
        uint8_t *p=arm_dma_pages(key,levels+1);
        MaliVm vm;
        if(!p)return "DMA unavailable";
        if(!mali_vm_init(&vm,p,levels,bits)||!mali_vm_data(&vm,CSF_SHARED,p+4096*levels)){
            arm_dma_free(p);return "DMA unavailable";
        }
        memset(p+4096*levels,0,4096);
        m->vm=vm;
    }
    if(mali_vm(m)->bits!=bits||!mali_unused(m))return "ownership changed";
    if(!gic_route(m->irq,1))return "IRQ unavailable";
    if(!gic_route(m->mmu_irq,1)){
        gic_route(m->irq,0);
        return "MMU IRQ unavailable";
    }
    if(data&&!gic_route(m->job_irq,1)){
        gic_route(m->irq,0);gic_route(m->mmu_irq,0);
        return "Job IRQ unavailable";
    }
    m->coherency=read32(m->base+0x304);
    write32(m->base+0x304,31); // non-coherent
    if((read32(m->base+0x304)&31)!=31){
        write32(m->base+0x304,m->coherency);
        mali_unroute(m);
        return "coherency unavailable";
    }
    m->result="in progress";
    mali_issue(m,MALI_UP);
    return m->result;
}
// Boot and PING use the job interrupt. HALT and DISABLE also accept
// the MCU status interrupt. One deadline samples silent stops.
static void mali_mcu_wait(MaliCsf *m,unsigned phase){
    uintptr_t b=m->base;
    m->phase=phase;
    m->due=arm_ticks()+(phase==MALI_PING||phase==MALI_STOP?(hz+9)/10:hz);
    write32(b+0x28,MALI_FAULT|CSF_CHANGED);
    write32(b+0x2008,m->fw.queue.vm.root?3:1);
    write32(b+0x1008,phase==MALI_STOP?0:CSF_GLOBAL);
    if(phase==MALI_BOOT)write32(b+0x700,2);
    else if(phase==MALI_STOP)write32(b+0x700,0);
    else csf_request(&m->fw,b,phase==MALI_HALT);
}
static void mali_terminate(MaliCsf *m){
    m->fw.queue.gi[0]&=~7u;
    m->phase=MALI_TERMINATE;
    m->due=arm_ticks()+hz;
    mali_frames=0;
    csf_group_notify(&m->fw,m->base);
}
static void mali_mcu_step(MaliCsf *m,unsigned event){
    uintptr_t b=m->base;
    MaliFirmware *fw=&m->fw;
    unsigned state=read32(b+0x704);
    dma_acquire();
    if(state==3){mali_finish(m,"CSF fatal");return;}
    // The job and status lines are independent and may arrive in either order.
    if(m->phase==MALI_BOOT&&(event&CSF_GLOBAL))fw->boot_seen=1;
    if(m->phase==MALI_BOOT&&fw->boot_seen&&state==1){
        if(!csf_global(fw)||(fw->queue.vm.root&&!csf_queue_open(fw,m->shaders))){
            mali_finish(m,"CSF interface unavailable");return;
        }
        mali_mcu_wait(m,MALI_PING);
    }else if(m->phase==MALI_PING&&(event&CSF_GLOBAL)&&state==1&&
             (fw->out[0]&csf_ping_mask(fw))==fw->ping){
        if(!fw->queue.vm.root){mali_mcu_wait(m,MALI_HALT);return;}
        m->phase=MALI_RUN;
        m->due=arm_ticks()+hz;
        write32(b+0x28,MALI_FAULT|CSF_CHANGED);
        write32(b+0x1008,CSF_GLOBAL|1);
        csf_submit(fw,b);
    }else if((m->phase>=MALI_RUN&&m->phase<=MALI_TERMINATE)&&(event&MALI_GROUP)){
        int retiring=m->phase==MALI_TERMINATE;
        int result=csf_group_event(fw,b);
        if(result<0||state!=1){mali_finish(m,"CSF stream fault");return;}
        if(result&&retiring){mali_mcu_wait(m,MALI_HALT);return;}
        if(result&&m->phase==MALI_RUN){
            MaliQueue *q=&fw->queue;
            dma_acquire();
            if(q->targets&&!q->stopping&&(q->sequence>1||valhall_copied(q))){
                m->phase=MALI_READY;
                m->due=UINT64_MAX; // IRQ only while idle
                m->result="Mali desktop ready";
                mali_targets=q->targets;
                mali_frames=1;
            }else mali_terminate(m);
        }
        if(arm_ticks()>=m->due){mali_finish(m,"CSF queue timeout");return;}
        write32(b+0x28,MALI_FAULT|CSF_CHANGED);
        write32(b+0x1008,CSF_GLOBAL|1);
    }else if(m->phase==MALI_HALT&&state==2&&
             (fw->version<0x04010000||(fw->out[0]&0x7000)==0x1000)){
        if(fw->out[4]){mali_finish(m,"CSF halt fault");return;}
        mali_mcu_wait(m,MALI_STOP);
    }else if(m->phase==MALI_STOP&&!state&&!read32(b+0x700)){
        write32(b+0x28,0);
        write32(b+0x24,CSF_CHANGED);
        mali_issue(m,fw->queue.vm.root?MALI_UNBIND:MALI_UNMAP);
    }else if(arm_ticks()>=m->due)mali_finish(m,"CSF timeout");
    else{
        if(event&CSF_CHANGED)write32(b+0x28,MALI_FAULT|CSF_CHANGED);
        if((event&(CSF_GLOBAL|MALI_GROUP))&&m->phase!=MALI_STOP)
            write32(b+0x1008,CSF_GLOBAL|(m->phase>=MALI_RUN&&m->phase<=MALI_TERMINATE));
    }
}
static void mali_step(MaliCsf *m){
    if(!m->due)return;
    unsigned status=__atomic_exchange_n(&m->event,0,__ATOMIC_ACQUIRE);
    if(!status&&m->phase<MALI_BOOT){
        if(arm_ticks()>=m->due)mali_finish(m,"IRQ timeout");
        return;
    }
    uintptr_t b=m->base;
    if((status&MALI_FAULT)||(read32(b+0x20)&MALI_FAULT)||(read32(b+0x2000)&(m->fw.queue.vm.root?3:1))){
        mali_finish(m,"GPU or MMU fault");return;
    }
    if(m->phase>=MALI_BOOT){mali_mcu_step(m,status);return;}
    if(status!=mali_expected(m->phase)||mali_pair(b+0x220)||mali_pair(b+0x160)!=(m->phase!=MALI_DOWN)){
        mali_finish(m,"unexpected cache state");return;
    }
    if(status==MALI_UPDATED||status==MALI_CONTEXT){
        uintptr_t as=b+(status==MALI_CONTEXT?0x2440:0x2400);
        uint64_t *root=m->phase==MALI_MAP?mali_vm(m)->root:
                       m->phase==MALI_BIND?m->fw.queue.vm.root:NULL;
        if((read32(as+0x28)&1)||mali_pair(as)!=(uintptr_t)root){
            mali_finish(m,"address space incomplete");return;
        }
    }
    if(m->phase==MALI_UNBIND)mali_issue(m,MALI_UNMAP);
    else if(m->phase==MALI_MAP&&m->fw.queue.vm.root)mali_issue(m,MALI_BIND);
    else if((m->phase==MALI_MAP||m->phase==MALI_BIND)&&m->fw.vm.root){
        if(read32(b+0x700)||read32(b+0x704)||read32(b+0x1000))
            mali_finish(m,"CSF ownership changed");
        else mali_mcu_wait(m,MALI_BOOT);
    }else if(m->phase==MALI_DOWN)mali_finish(m,NULL);
    else mali_issue(m,m->phase+1);
}
