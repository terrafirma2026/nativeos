// Gen9 DE_PIPE, plane 1 flip done. Only claim an idle master and pipe.
// https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/i915/i915_reg.h#L2322-L2389
enum { SKL_MASTER=0x44200, SKL_PIPE_MASK=0x44404, SKL_FLIP_DONE=1u<<3 };
static volatile uint32_t *flip_mask(void){
    return (volatile uint32_t *)(gpu.regs+SKL_PIPE_MASK+16*gpu.irq_pipe);
}
static int flip_ack(volatile uint32_t *mask){
    if(mask[1]&SKL_FLIP_DONE){
        mask[1]=SKL_FLIP_DONE; // IIR, write one to clear only our bit
        (void)mask[1];
        return 1;
    }
    return 0;
}
static void flip_irq_stop(void){
    if(!gpu.irq)return;
    volatile uint32_t *master=(volatile uint32_t *)(gpu.regs+SKL_MASTER);
    volatile uint32_t *mask=flip_mask();
    *master=0;
    mask[2]=0; // IER
    flip_ack(mask);
    *mask=gpu.saved_mask;
    (void)*mask;
    irq_stop(gpu.device,&gpu.irq,NULL);
}
static int flip_irq_start(void){
    if(gpu.irq)return gpu.irq_pipe==(unsigned)gpu.pipe;
    if(!skl_running(gpu.regs,gpu.pipe))return 0;
    gpu.irq_pipe=gpu.pipe;
    volatile uint32_t *master=(volatile uint32_t *)(gpu.regs+SKL_MASTER);
    volatile uint32_t *mask=flip_mask();
    if(*master||mask[2]||mask[1]==UINT32_MAX)return 0;
    gpu.saved_mask=*mask;
    if(!device_irq_start(gpu.device,VECTOR_GPU,0,&gpu.irq))return 0;
    gpu.seen=gpu_irqs;
    flip_ack(mask);
    *mask=gpu.saved_mask&~SKL_FLIP_DONE;
    mask[2]=SKL_FLIP_DONE;
    *master=1u<<31;
    return (*master>>31)&&mask[2]==SKL_FLIP_DONE&&!(*mask&SKL_FLIP_DONE);
}
