// Only this adapter touches the NRD1 mailbox. Each accepted request owns a
// separate DMA slice so subsequent callbacks can immediately reuse scratch.
_Static_assert((int)ND_USB_MAX==USB_JOB_BYTES&&(int)ND_USB_CONTROL==USB_CONTROL&&
               (int)ND_USB_ALTERNATE==USB_ALTERNATE&&(int)ND_USB_CANCEL==USB_CANCEL,"USB mailbox ABI");
static const char *module_usb_reply(UsbBinding *b,const NativeUsb *io,const uint8_t *scratch){
    if(io->count>ND_USB_BATCH)return "Invalid USB batch.";
    if(io->op){
        if(io->type>255||io->request>255||io->value>65535||io->index>65535||
           io->length>65535)return "Invalid USB control request.";
        UsbSetup q={io->type,io->request,io->value,io->index,io->length};
        if(!usb_class_service(b,io->op,q,io->service_tag,scratch))return "USB operation unavailable.";
    }
    if(io->address&&!usb_class_submit(b,io->address,io->bytes,0,scratch))return "Invalid USB request.";
    for(unsigned i=0;i<io->count;i++){
        NativeUsbRequest r=io->queue[i];
        unsigned bytes=r.full?ND_USB_MAX:r.bytes;
        if((r.full&&r.bytes)||r.offset+bytes>ND_USB_MAX||!usb_class_submit(b,r.address,bytes,r.tag,scratch+r.offset))
            return "USB batch stopped at rejected request.";
    }
    return NULL;
}
static const char *module_usb_call(Module *m,unsigned event){
    UsbBinding *b=m->usb.bound;
    NativeUsb *io=(void *)(module_pci_mail(&m->image)+1);
    __builtin_memset(io,0,offsetof(NativeUsb,queue));
    unsigned actual=0;
    uint8_t *scratch=m->image.space.scratch;
    if(b){
        io->speed=b->speed;io->mask=b->mask;io->config_bytes=usb_word(b->config+2);
        unsigned in=b->mask&0xaaaaaaaau,out=b->mask&0x55555555u;
        if(in){
            unsigned ep=__builtin_ctz(in);
            io->in=usb_address_from_dci(ep);io->in_bytes=usb_class_limit(b->endpoint+ep);
            io->iface=b->endpoint[ep].iface;
        }
        if(out){
            unsigned ep=__builtin_ctz(out);
            io->out=usb_address_from_dci(ep);io->out_bytes=usb_class_limit(b->endpoint+ep);
            if(!in)io->iface=b->endpoint[ep].iface;
        }
        if(event==ND_ATTACH){
            __builtin_memcpy(scratch,b->config,io->config_bytes);
            __builtin_memcpy(scratch+4096,&b->available,sizeof b->available);
        }
        if(event==ND_USB_DONE){
            UsbJob *j=b->completed;
            UsbTransfer *r=&j->request;
            io->completed=j->address;io->tag=j->tag;io->done_op=j->op;
            io->result=r->result==USB_DEV_COMPLETE?ND_USB_OK:
                       r->result==USB_DEV_CANCELLED?ND_USB_CANCELLED:ND_USB_ERROR;
            if(io->result==ND_USB_OK){
                if(r->actual>r->bytes)return "Invalid USB completion.";
                actual=r->actual;
                if((j->address&128)&&actual)__builtin_memcpy(scratch,r->data,actual);
            }
        }
    }else if(event!=ND_DETACH)return "Waiting for USB device.";
    const char *why=module_call(&m->image,event,NULL,actual);
    return why||!b?why:module_usb_reply(b,io,scratch);
}
static void module_usb_event(UsbClass *d,unsigned event){
    Module *m=d->context;
    const char *why=module_usb_call(m,event==USB_CLASS_ATTACH?ND_ATTACH:
                                     event==USB_CLASS_DONE?ND_USB_DONE:ND_DETACH);
    if(why){
        if(event==USB_CLASS_ATTACH&&!d->bound->pending)usb_class_detach(d->bound);
        copy_text(m->image.status,sizeof m->image.status,why);
    }
}
