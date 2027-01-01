// One read pair per executor turn. The single SSH command owns this state.
// Neither a device pointer nor a DMA ticket survives a return to the desktop.
static struct {
    NativeTimer alarm;
    UINT64 start,nv_start,usb_start;
    unsigned good,echo,frames,revision;
    UINT8 ref[512];
} io_test;
static void io_test_alarm(NativeTimer *t,uint64_t late){
    // Only the first 1,000 wakes fit. Stop scheduling measurement IRQs
    // once the buffer fills. The read workload continues for the full second.
    if(irq_wait_mode!=IRQ_MEASURE)return;
    uint64_t now=t->due+late;
    timer_set(now,now+ticks_us(100),t);
}
static void io_test_cancel(void){
    if(!io_test.alarm.fire)return;
    timer_cancel(&io_test.alarm);
    io_test.alarm.fire=NULL;
    irq_wait_mode=IRQ_IDLE;
}
// Validate before releasing the DMA lease to a different reader.
typedef struct {IoWork read,*waiter;UINT32 ticket;} IoPair;
static int paired_sector(void *ctx,Engine *e){
    IoPair *pair=ctx;
    int rc=nv_step(&pair->ticket,e);
#ifdef NATIVE_TRACE
    if(rc==IO_DONE)trace_callback(pair->ticket);
#endif
    if(rc&&pair->waiter)io_signal(&pair->waiter);
    return rc==IO_DONE&&u16le(nv.dma->data+510)!=0xaa55?IO_FAILED:rc;
}
static int paired_join(void *ctx,Engine *e){
    (void)e;
    IoPair *pair=ctx;
    if(!pair->read.result)io_listen(&pair->waiter);
    return pair->read.result;
}
// Return zero between pairs, a signed report length on completion or error.
static int io_test_report(Report *r){
    if(!io_test.alarm.fire){
        if(!clock_ready||!storage_nvme()||nv.stage!=20||!nv_queue_idle()||!usb_disk[0]){
            SAY("Requires timer, idle NVMe and mounted /usb.\r\n");return -(int)r->n;
        }
        if(!usb_blocks(0,0,1,io_test.ref)){
            SAY("USB reference read failed.\r\n");return -(int)r->n;
        }
        io_test.revision=ws_revision(2);
        io_test.good=0;
        io_test.echo=icmp_out;io_test.frames=desk.presents;
        io_test.nv_start=nv_irqs;io_test.usb_start=usb_irqs;
        io_test.start=ordered_time();
        io_test.alarm.fire=io_test_alarm;
        irq_measure_start();
        timer_after_us(100,&io_test.alarm);
        return 0;
    }
    UINT64 elapsed=ticks()-io_test.start;
    int ok=usb_disk[0]&&ws_revision(2)==io_test.revision;
    if(ok&&elapsed<hz&&!session_ended){
        UINT8 sector[512];
        UINT32 ticket=nv_begin(READ_SECTOR,nv.vol.disk.first,1,NULL);
        if(ticket){
            // Match the NVMe completion even when USB is the slower drive.
            // This frame owns both records until the join, including on unplug.
            IoPair pair={.ticket=ticket};
            int queued=io_submit(&pair.read,paired_sector,&pair,&nv);
            int usb_ok=usb_blocks(0,0,1,sector);
            int rc=queued?io_await(paired_join,&pair,NULL):io_await(paired_sector,&pair,&nv);
            if(rc==IO_DONE&&usb_ok&&eq(io_test.ref,sector,sizeof sector)){
                io_test.good++;
                return 0;
            }
        }
        elapsed=ordered_time()-io_test.start;
        ok=0;
    }
    io_test_cancel();
    uint64_t lat[4];
    irq_measure_finish(lat);
    SAY("Read-only NVMe + USB | verified pairs ");DEC(io_test.good);
    SAY(" | elapsed us ");DEC((elapsed/hz)*1000000+(elapsed%hz)*1000000/hz);ENDL();
    SAY("NVMe IRQs ");DEC(nv_irqs-io_test.nv_start);SAY(" | USB IRQs ");DEC(usb_irqs-io_test.usb_start);
    SAY(" | ping replies ");DEC(icmp_out-io_test.echo);SAY(" | presents ");DEC(desk.presents-io_test.frames);ENDL();
    SAY("Timer wake samples ");DEC(lat[0]);SAY(" | median ticks ");DEC(lat[1]);
    SAY(" | p99 ticks ");DEC(lat[2]);SAY(" | max ticks ");DEC(lat[3]);ENDL();
    if(!ok||!io_test.good){SAY("Read failed or data changed.\r\n");return -(int)r->n;}
    return r->n;
}
