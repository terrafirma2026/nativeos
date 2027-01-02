#include "filesystem/usb_format.h"
static void usb_host_report(Report *r,Device *d){
    XHost *hc=xhost_for(d);
    SAY("xHCI ");bdf(r,d);
    if(!hc){SAY(" | inactive\r\n");return;}
    const char *error=xirq_error(hc->state);
    if(error){SAY(" | unavailable | ");SAY(error);ENDL();return;}
    if(hc->state!=X_RUNNING){SAY(" | stopped at stage ");DEC(hc->state);ENDL();return;}
    volatile UINT8 *p=hc->cap;
    unsigned n=hc->ports;
    SAY(" | ports ");DEC(n);SAY(" | running | slot limit ");DEC(hc->slots);
    SAY(" | ");SAY(irq_name(hc->mode));ENDL();
    SAY("Changes ");DEC(hc->changes);SAY(" | attached ");DEC(hc->attached);SAY(" | released ");DEC(hc->removed);
    if(hc->last_port){SAY(" | last port ");DEC(hc->last_port);SAY(hc->last_connected?" connected":" disconnected");}
    if(hc->quarantined){SAY(" | quarantined ");DEC(hc->quarantined);}
    ENDL();
    for(unsigned i=1;i<=n;i++){
        UINT32 st=mm32(p,p[0]+0x400+(i-1)*16);
        if(!(st&1))continue;
        SAY("  Port ");DEC(i);SAY(" speed ID ");DEC((st>>10)&15);
        if(hc->root&&i<=hc->ports&&hc->root[i].due)SAY(" settling");
        if(hc->root&&i<=hc->ports&&hc->root[i].waiting)SAY(" waiting for slot");
        for(unsigned depth=0;depth<=USB_HOPS;depth++)for(unsigned j=0;j<hc->used;j++){
            XSlot *s=hc->slots_used[j];
            if(!s)continue;
            if(s->port!=i||usb_depth(s->route)!=depth)continue;
            if(s->route){
                ENDL();SAY("    Port ");DEC(i);
                for(unsigned path=s->route;path;path>>=4){SAY(".");DEC(path&15);}
                SAY(" speed ID ");DEC(s->speed);
            }
            SAY(" ");HEX(s->vid,4);SAY(":");HEX(s->pid,4);
            if(s->external&&s->external->driver){
                UsbClass *d=s->external->driver;
                SAY(" ");SAY(d->name?d->name:"USB module");SAY(" | ");SAY(usb_builtin_status(d));
                BtRadio *rbt=usb_radio(d);
                if(rbt){
                    BtUsb *u=d->context;
                    SAY(" | op ");HEX(rbt->error?rbt->failed_op:rbt->opcode,4);SAY(" error ");DEC(rbt->error);
                    if(rbt->error==261){SAY(" endpoint ");HEX(u->failed_ep,2);}
                    SAY(" variant ");DEC(rbt->variant);SAY(" revision ");DEC(rbt->revision);
                    SAY(" | peers ");DEC(rbt->count);
                    unsigned named=0;
                    for(unsigned k=0;k<rbt->count;k++)named+=!!rbt->peer[k].name[0];
                    SAY(" named ");DEC(named);
                    if(u->fw.attempted){
                        SAY(" | firmware bytes ");DEC(u->fw.pos);
                        if(u->fw.accepted)SAY(" accepted");
                        if(u->fw.booting)SAY(" reset sent");
                        if(u->fw.ddc_pos){SAY(" DDC ");DEC(u->fw.ddc_pos);}
                    }
                }
                SAY(" | endpoints ");HEX(s->external->mask,8);
            }
            if(s->cls==USB_HID){
                if(s->protocol&1){SAY(s->key_plan.bytes?" keyboard HID":" keyboard boot");SAY(" | local actions ");DEC(s->keys);}
                if(s->mouse){
                    MouseInput *m=s->mouse;
                    SAY(m->layout.count?" mouse HID":" mouse boot");
                    SAY(" | interval us ");DEC(m->interval_us);
                    SAY(" | reports/s ");DEC(m->rate);
                    SAY(" | reports ");DEC(m->reports);SAY(" | ignored ");DEC(m->rejected);
                    SAY(" | queued buffers ");DEC(m->depth);
                }
            }
            else if(s->audio){
                SAY(" USB audio 48 kHz");
                for(unsigned in=0;in<2;in++){
                    UsbPcm *a=s->audio->stream+in;
                    if(!a->fmt.alt)continue;
                    SAY(in?" | input ":" | output ");DEC(a->fmt.channels);
                    SAY(" ch packets ");DEC(a->packets);
                    if(a->xruns){SAY(in?" overruns ":" underruns ");DEC(a->xruns);}
                    if(a->error){SAY(" error ");DEC(a->error);}
                }
            }
            else if(s->cls==USB_HUB){SAY(" hub | ports ");DEC(s->ports);}
            else if(s->cls==USB_STORAGE){
                SAY(" storage | MiB ");DEC(s->capacity>>20);
                if(!s->ready||s->diag){SAY(" phase ");DEC(s->phase);SAY(" sense ");HEX(s->sense,6);}
                if(s->stalls){SAY(" recovered stalls ");DEC(s->stalls);}
                if(s->writes){SAY(" writes ");DEC(s->writes);SAY(" max ms ");DEC(s->slowest);}
                if(s->failed_io){
                    SAY(s->failed_io==2?" write":" read");SAY(" LBA ");DEC(s->failed_lba);
                    SAY(" stage ");DEC(s->failed_phase&15);
                    SAY(s->failed_result==1?" sense ":" transport ");HEX(s->failed_result==1?s->sense:s->diag,6);
                }
                for(unsigned k=0;k<X_MOUNTS;k++)if(s==usb_disk[k]){
                    SAY(" /usb");if(k)DEC(k+1);SAY(usb_writable(k)?" read-write ":" read-only ");SAY(usb_format(k));
                    if(!usb_writable(k)){
                        SAY(" (");SAY(usb_readonly_reason(k));
                        if(!s->writable){
                            SAY(" | ");SAY(s->protection==2?"write protected":s->protection==1?"flush unsupported":"mode unknown");
                            SAY(" | mode ");HEX(s->mode,8);SAY(" sense ");HEX(s->sense,6);
                        }
                        SAY(")");
                    }else SAY(s->cache==2?" | write-through":" | sync");
                    uint64_t total=0,free_bytes=0;
                    if(volume_space(k+2,&total,&free_bytes)){
                        SAY(" | free ");DEC(free_bytes>>20);SAY(" / ");DEC(total>>20);SAY(" MiB");
                    }
                }
            }
            if(!s->external||!s->external->driver)
                SAY(s->ejected?" ejected":s->ready?" ready":s->probe_due?" probing":" unbound");
            if(s->retries){SAY(" | TD resumes ");DEC(s->retries);}
            if(s->diag){SAY(" code ");DEC(s->diag);}
        }
        ENDL();
    }
}
static void usb_report(Report *r,int start){
    if(start)drivers_attach_usb();
    SAY("USB IRQs ");DEC(usb_irqs);ENDL();
    unsigned count=0;
    for(Device *d=pci_first(PCI_SERIAL_BUS);d;d=pci_next(d)){
        if((d->class_rev>>8)!=0x0c0330)continue;
        usb_host_report(r,d);count++;
    }
    if(!count)SAY("No xHCI controller\r\n");
}
