static void gpu_report(Report *r){
    if(gpu.kind==GPU_INTEL){
        SAY("Intel Skylake 8086:");HEX(gpu.device->id>>16,4);
    }else SAY(graphics.name?graphics.name:"Linear framebuffer");
    SAY(" | ");DEC(screen.width);SAY("x");DEC(screen.height);
    SAY(" | ");DEC(connected.count);SAY(" connected | ");DEC(outputs.count);
    SAY(" independent | revision ");DEC(monitor_revision);ENDL();
    SAY("Scanout | ");
    SAY(graphics.features&GPU_DMA?"2D transfer and flush":graphics.features&GPU_FLIP?(gpu.kind==GPU_INTEL?"vblank flip":"DISPI pan"):
        (gpu.pipe>=0&&outputs.count==1?"scanline-aware strips":"direct strips"));
    SAY(" | completed presents ");DEC(gpu.retired);
    SAY(" | pending ");DEC(!!gpu.pending);SAY(" | faults ");DEC(gpu.failures);
    if(gpu.kind==GPU_VIRTIO){SAY(" | IRQs ");DEC(gpu_irqs);}
    SAY(" | supplied bytes ");DEC(gpu_fb[0].bytes);ENDL();
    if(gpu_switching()){SAY("Mode change in progress");ENDL();return;}
    if(trial.phase){SAY("Confirm display mode within ");DEC(ui_mode_trial());SAY(" s");ENDL();}
    if(gpu.regs){
        SAY("Intel | live pins ");HEX(gpu.mask,2);
        if(gpu.pipe>=0){
            SAY(" | pipe ");DEC(gpu.pipe);
            SAY(" | frame ");DEC(skl_frame(gpu.regs,gpu.pipe));
            SAY(" | line ");DEC(skl_scanline(gpu.regs,gpu.pipe));
        }
        ENDL();
    }
    for(unsigned i=0;i<connected.count;i++){
        const UiMonitor *m=connected.monitors+i;
        DEC(i+1);SAY(" ");SAY(m->name);
        SAY(m->primary?" | primary":m->mirrored?" | mirror":m->active?" | extended":" | connected");
        if(m->width){
            SAY(" | ");DEC(m->width);SAY("x");DEC(m->height);
            GpuTiming live;
            if(gpu.regs&&m->id>=16&&m->id<=20&&connected.index[i]<gpu_count&&
               !gpu.pending&&skl_mode_current(gpu.regs,gpu.route[m->id-16],
                                              &gpu_fb[connected.index[i]].mode,&live)){
                SAY(" | stream ");DEC(timing_millihz(&live));SAY(" mHz");
            }else if(m->hz){SAY(" | EDID ");DEC(m->hz);SAY(" Hz");}
            if(!m->mirrored){
                SAY(" | ");if(m->x<0)SAY("-");DEC(m->x<0?-m->x:m->x);
                SAY(",");if(m->y<0)SAY("-");DEC(m->y<0?-m->y:m->y);
            }
        }
        ENDL();
    }
}
