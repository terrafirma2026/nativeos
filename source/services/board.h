// Bounded diagnostics and USB eject. No raw addresses accepted from the network.
// Keep report formatting compact. Measurement kernels retain -O3.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("Os")
#endif
#include "reports/format.h"
#include "reports/monitor.h"
#ifdef NATIVE_TRACE
#include "reports/trace.h"
#endif
#include "reports/store.h"
#include "reports/storage.h"
#include "reports/dma.h"
#include "reports/channels.h"
static void bdf(Report *r,const Device *d){
    HEX(d->key>>16&255,2);SAY(":");HEX(d->key>>11&31,2);SAY(".");DEC(d->key>>8&7);
}
#include "drivers/pci/names.h"
#include "reports/hda.h"
static void pci_report(Report *r,int bars){
    SAY("PCI segment 0 | functions ");DEC(device_count);SAY(" | firmware ");DEC(firmware_count);
    if(hardware.pci_incomplete)SAY(" | inventory truncated");
    ENDL();
    for(unsigned i=0;i<device_count;i++){
        Device *d=devices+i;
        if(bars){
            for(unsigned j=0;j<6;j++)if(d->bar[j]){
                bdf(r,d);SAY(" BAR");DEC(j);SAY(" ");
                if(d->bar[j]&1){SAY("IO ");HEX(d->bar[j]&~3u,4);}
                else{HEX(pci_base(d,j),8);SAY(" bytes ");DEC(d->length[j]);}
                ENDL();if((d->bar[j]&7)==4)j++;
            }
            continue;
        }
        bdf(r,d);SAY(" ");HEX(d->id&65535,4);SAY(":");HEX(d->id>>16,4);SAY(" ");
        HEX(d->class_rev>>8,6);SAY(" r");HEX(d->class_rev&255,2);SAY(" ");
        SAY(pci_class_name(d->class_rev>>8,1));
        if((d->class_rev>>16)==0x0403){SAY(" | ");hda_pci_line(r,i);}
        if(d->msix)SAY(" MSI-X");
        if(d->msi)SAY(" MSI");
        if(d->key==nic_key)SAY(virt.common?" [virtio-net]":" [rtl8168h]");
        if(d->key==nv.pci&&nv.stage==20)SAY(" [boot]");
        ENDL();
    }
}
static int memory_check(void){
    UINT64 before=available,a=pages_get(16,0),b=pages_get(16,1);
    int ok=a&&b&&a!=b;
    if(ok){
        volatile UINT64 *x=(void *)(UINTN)a,*y=(void *)(UINTN)b;
        for(unsigned i=0;i<8192;i++){x[i]=a+i;y[i]=~(b+i);}
        for(unsigned i=0;i<8192;i++){if(x[i]!=a+i||y[i]!=~(b+i))ok=0;x[i]=y[i]=0;}
    }
    if(a)pages_put(a);
    if(b)pages_put(b);
    return ok&&before==available;
}
static void rtc_report(Report *r){
    EFI_TIME t;
    if(!wall_calendar(ticks(),&t)){SAY("RTC unavailable\r\n");return;}
    SAY("RTC ");DEC(t.Year);SAY("-");rnumber(r,t.Month,10,2);SAY("-");rnumber(r,t.Day,10,2);
    SAY(" ");rnumber(r,t.Hour,10,2);SAY(":");rnumber(r,t.Minute,10,2);SAY(":");rnumber(r,t.Second,10,2);
    SAY(" (derived from the boot clock sample and elapsed ticks)\r\n");
}
static void board_report(Report *r){
    SAY(manufacturer);SAY(" ");SAY(model_name);ENDL();
    SAY("DMA mapping ");SAY(hardware.mapping);ENDL();
    SAY("PCI functions ");DEC(device_count);SAY(" | Ethernet ");if(nic_key)bdf(r,pci_device(nic_key));
    SAY(" | ");SAY(storage_name());
    if(nv.stage==20&&pci_device(nv.pci)){SAY(" ");bdf(r,pci_device(nv.pci));}
    ENDL();
    hda_inventory_report(r);
    if(storage_profile()!=STORAGE_LIVE){
        SAY(storage_name());SAY(" ");SAY(irq_name(nv_irq_mode));
        SAY(" | IRQ ");DEC(nv_irqs);SAY(" | idle waits ");DEC(nv_waits);
        if(storage_nvme()){SAY(" | timeouts ");DEC(nv_timeouts);}
        ENDL();
    }
    SAY("xHCI ");
    unsigned found=0;
    for(unsigned i=0;i<device_count;i++)if((devices[i].class_rev>>8)==0x0c0330){
        if(found++)SAY(", ");
        bdf(r,devices+i);
    }
    if(!found)SAY("absent");
    Device *d=pci_class(0x010601);SAY(" | AHCI ");if(d)bdf(r,d);else SAY("absent");ENDL();
}
#include "platform/sensors.h"
#include "reports/desktop.h"
#include "reports/gpu.h"
#include "reports/usb.h"
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
#include "reports/latency.h"
#ifndef NATIVE_PORTABLE
#include "reports/desktop_bench.h"
static void cycle_report(Report *r);
#endif
#include "reports/io_test.h"
#include "reports/copy_bench.h"
#include "reports/simd_report.h"
#ifdef NATIVE_INT8
#include "reports/int8.h"
#include "reports/inference.h"
#endif
void lab_board_cancel(unsigned code){
    extern void ws_audit_cancel(void);
    if(code==52)io_test_cancel();
    else if(code>=20&&code<28)ws_audit_cancel();
}
static int module_check(Report *r);
__attribute__((cold)) int lab_board(unsigned code,unsigned char *dst,unsigned cap){
    Report out={dst,0,cap},*r=&out;
#ifdef NATIVE_INT8
    if(code>=83&&code<=97)return int8_report(r,code);
    if(code>=98&&code<=109)return infer_report(r,code);
#endif
    if(code>=55&&code<=67){
        int rc=dma_report(r,code-55);
        if(code!=55||rc<=0)return rc;
        channel_report(r,storage_name());
        return (int)r->n;
    }
    switch(code){
    case 68:return module_check(r);
    case 69:case 70:storage_report(r,code==70);break;
#ifndef NATIVE_PORTABLE
    case 71:desktop_bench(r);break;
    case 72:cycle_report(r);break;
#ifdef NATIVE_TRACE
    case 79:case 80:case 81:case 82:trace_report(r,code);break;
#endif
#endif
    case 30:case 31:case 32:case 33:case 34:case 35:desktop_report(r,code-30);break;
    case 36:if(!latency_report(r))return -(int)r->n;break;
    case 37:if(!copy_report(r))return -(int)r->n;break;
    case 38:simd_report(r);break;
    case 52:return io_test_report(r);
    case 53:gpu_report(r);break;
    case 54:desktop_report(r,12);break;
    case 44:case 45:case 46:case 50:
        if(code!=44)wifi_load(code==50?WIFI_SCAN:code==46?WIFI_BOOT:WIFI_VERIFY);
        SAY(wifi.status);ENDL();
        if(radio_device&&!radio_is_quz()){
            SAY("Intel 8265 | HW ");HEX(wifi.rev,8);SAY(" RF ");HEX(wifi.rf,8);
            SAY(wifi.blocked?" | RF blocked":"");ENDL();
            SAY("Firmware ");SAY(wifi.verified?"API 36 verified":"not verified");
            SAY(" | DMA bytes ");DEC(wifi.loaded);SAY(" | IRQs ");DEC(wifi_irqs);ENDL();
            SAY("RX buffers ");DEC(wifi.events+wifi.init_events);SAY(" | last ");HEX(wifi.last,4);
            SAY(" | interrupt status ");HEX(wifi.csr,8);ENDL();
            if(wifi.alive){
                SAY("INIT ALIVE | SCD ");HEX(wifi.scd,8);
                SAY(" | NVM replies ");DEC(wifi.replies);SAY("/");DEC(wifi.commands>3?3:wifi.commands);
                SAY(" | status ");HEX(wifi.nvm_status,4);ENDL();
                if(wifi.replies<3&&wifi.replies!=wifi.commands){
                    SAY("Response sequence ");HEX(wifi.seq,4);SAY(" | section ");DEC(wifi.section);
                    SAY(" | bytes ");DEC(wifi.bytes);SAY(" | packet length ");DEC(wifi.pkt_len);ENDL();
                }
                if(wifi.replies==3){
                    SAY("Calibration ");SAY(wifi.cal_done?"complete":"pending");SAY(" | records ");DEC(wifi.cal_count);
                    SAY(" | bytes ");DEC(wifi.cal_bytes);SAY(" | types ");HEX(wifi.cal_types,2);ENDL();
                    SAY("NVM ");HEX(wifi.nvm,8);SAY(" | TX/RX antenna masks ");
                    HEX(wifi.txant,1);SAY("/");HEX(wifi.rxant,1);
                    SAY(" | 2.4/5 GHz channel flags ");DEC(wifi.channels[0]);SAY("/");DEC(wifi.channels[1]);ENDL();
                }
            }
            if(wifi.runtime){
                SAY("Runtime ");SAY(wifi.runtime_alive?"ALIVE":"no reply");SAY(" | DMA bytes ");DEC(wifi.loaded-wifi.init_bytes);
                SAY(" | command replies ");DEC(wifi.ack);SAY("/");DEC(wifi.commands);ENDL();
            }
            if(wifi.attempted&&(!wifi.alive||(wifi.runtime&&!wifi.runtime_alive))){
                SAY("Adapter CPU status ");HEX(wifi.cpu1,8);SAY(" ");HEX(wifi.cpu2,8);
                SAY(" | control ");HEX(wifi.control,8);
                SAY(" | RX ");HEX(wifi.readptr,8);SAY("/");HEX(wifi.writeptr,8);ENDL();
            }
            if(wifi.want_scan){
                SAY("Profile ");DEC(wifi.profile);SAY(" | channels ");DEC(wifi.scan_channels);
                SAY(" | frames ");DEC(wifi.scan_frames);SAY(" | networks ");DEC(wlan.count);
                SAY(" | status ");DEC(wifi.scan_status);ENDL();
            }
            if(wifi.dma&&!wifi.owned){SAY("DMA stop unconfirmed. Pages reserved until reboot.");ENDL();}
            if(sta.name[0]){
                SAY("Station channel ");DEC(sta.ap.channel);SAY(" | TX ");DEC(sta.sent);
                SAY(" | completed ");DEC(sta.done);SAY(" | status ");HEX(sta.tx_result,4);
                SAY(" | RX ");DEC(sta.received);SAY(" | AP status ");DEC(sta.reason);
                SAY(" | EAPOL ");DEC(sta.eapol);SAY(" | step ");DEC(sta.step);ENDL();
            }
        }else if(radio){
            SAY(radio->name);SAY(" | networks ");DEC(wlan.count);ENDL();
        }
        if(radio){
            if(sta.phase>=STA_DHCP){
                SAY("Wi-Fi MAC ");
                for(unsigned j=0;j<6;j++){if(j)SAY(":");HEX(sta.local[j],2);}
                if(sta.phase==STA_UP){
                    SAY(" | DHCP ");
                    for(unsigned j=0;j<4;j++){if(j)SAY(".");DEC((sta.ip.addr>>(24-8*j))&255);}
                    SAY(" | lease seconds ");DEC(sta.ip.lease);
                }
                ENDL();
                if(radio_device&&!radio_is_quz()){
                    SAY("CCMP RX ");DEC(sta.rx_ok);SAY(" TX ");DEC(sta.tx_ok);
                    SAY(" rejected ");DEC(sta.rejected);ENDL();
                }
                SAY("ARP ");DEC(sta.arp);SAY(" | ICMP replies ");DEC(sta.ping);ENDL();
            }
            SAY("Ethernet unchanged.");ENDL();
        }
        break;
    case 49:
        if(!ha_init()){SAY(sound.status);ENDL();break;}
        SAY("HDA subsystem ");HEX(pci_read(hd.dev->key,0x2c),8);ENDL();
        for(unsigned i=1;i<HD_NODES;i++){
            HDNode *w=hd.codec->node+i;
            if(!w->caps)continue;
            HEX(i,2);SAY(" ");HEX(w->caps,8);
            if(ha_type(i)==4){SAY(" pin ");HEX(w->pin,8);SAY(" config ");HEX(w->config,8);}
            for(unsigned j=0;j<w->count;j++){SAY(" ");HEX(w->link[j],2);}
            ENDL();
        }
        break;
    case 48:desktop_report(r,10);break;
    case 51:desktop_report(r,11);break;
    case 43:case 47:
        if(code==47)sound_action(SOUND_PREVIEW,0,0);
        hda_inventory_report(r);
        if(code==47||hd.started||sound.channels[0].count){SAY(sound.status);ENDL();}
        if(hd.started){
            SAY("Codec ");HEX(hd.codec->id,8);SAY(" | IRQs ");DEC(audio_irqs);
            SAY(" | previews ");DEC(hd.complete);SAY(" | input buffers ");DEC(hd.captures);ENDL();
        }
        for(unsigned i=0;i<2;i++){
            SoundChannel *c=sound.channels+i;
            SAY(i?"Input ":"Output ");SAY(c->count?c->ports[c->selected].label:"unavailable");
            SAY(" | ");DEC(c->level);SAY(c->muted?"% muted":"%");ENDL();
            for(unsigned j=0;j<c->count;j++){
                SAY(j==c->selected?"  * ":"    ");DEC(j+1);SAY(" ");SAY(c->ports[j].label);ENDL();
            }
        }
        break;
    case 39:case 40:case 41:case 42:desktop_report(r,code-33);break;
    case 1:case 2:pci_report(r,code==2);break;
    case 3:case 4:
        if(code==4)SAY(memory_check()?"PASS regular + DMA32 allocation, write, read, free\r\n":"FAIL page test\r\n");
        SAY("Native RAM ");DEC(ram_in_use()*4);SAY(" KiB | boot allocations ");DEC(boot_pages*4);
        SAY(" KiB | runtime ");DEC((managed-available)*4);SAY(" KiB");ENDL();
        SAY("Managed ");DEC(managed*4);SAY(" KiB | free ");DEC(available*4);
        SAY(" KiB | ranges ");DEC(used_ranges);SAY(" | skipped pages ");DEC(skipped);ENDL();
        if(!policy.root){SAY("Cache policy | firmware (unverified)");ENDL();break;}
        SAY("RAM mappings merged at boot | 2 MiB ");DEC(merged_2m);
        SAY(" | 1 GiB ");DEC(merged_1g);ENDL();
        SAY("Pool WB | excluded pages ");DEC(cache_excluded);
        SAY(" | framebuffer ");SAY(type_name(frame_type));
        SAY(" (");SAY(display_request);SAY(")");ENDL();
        SAY("MMIO | Ethernet ");SAY(type_name(span_type(&policy,virt.common?(UINTN)virt.common:bar,virt.common?56:256)));
        SAY(" | NVMe ");SAY(type_name(span_type(&policy,nv.mmio,8192)));
        for(unsigned i=0;i<xhost_count;i++){
            SAY(" | xHCI ");bdf(r,xhosts[i].dev);SAY(" ");
            SAY(xhosts[i].cap?type_name(span_type(&policy,(UINTN)xhosts[i].cap,4096)):"unmapped");
        }
        ENDL();
        SAY("Cache line ");DEC(CACHE_LINE);SAY(" B | worker reply ");DEC(sizeof(Worker));SAY(" B");ENDL();break;
    case 5:rtc_report(r);break;
    case 6:board_report(r);break;
    case 7:sensors_report(r);break;
    case 8:watch_report(r);break;
    case 9:sata_report(r);break;
    case 10:case 11:usb_report(r,code==11);break;
    case 12:case 13:case 14:{
        UsbInfo device=bt_current(0);
        BtRadio *bt=device.radio;
        if(!bt){SAY("No Bluetooth controller");ENDL();break;}
        if((code==13&&bt->state==BT_READY)||(code==14&&bt->state==BT_SCANNING))bt_scan(bt);
        SAY(device.driver);SAY(" | ");SAY(bt_status(bt));SAY(" | LE devices ");DEC(bt->count);ENDL();break;
    }
    case 15:desktop_report(r,13);break;
    default:
        if(code>=20&&code<28){
            extern int ws_audit(unsigned,unsigned*);
            unsigned a[8]={0};
            int done=ws_audit(code-20,a);
            if(!done)return 0;
            if(done>0){
                SAY("exFAT allocation check | entries ");DEC(a[0]);SAY(" | referenced clusters ");DEC(a[1]);
                SAY(" | cluster bytes ");DEC(a[6]);SAY(" | first free ");DEC(a[5]);
                SAY(" | unreferenced ");DEC(a[2]);
                if(a[2]){SAY(" | first ");DEC(a[3]);SAY(" FAT ");HEX(a[4],8);}
                ENDL();
            }else{
                SAY("Check incomplete. Requires idle exFAT with supported entries. Reads ");DEC(a[7]);ENDL();return -(int)r->n;
            }
        }else if(code>=12&&code<20){
            if(usb_eject(code-12))SAY("Unmounted. Safe to remove.\r\n");
            else{SAY("Eject failed. Check mount, handles and flush status.\r\n");return -(int)r->n;}
        }
        break;
    }
    return r->n;
}
#undef DEC
#undef HEX
#undef SAY
#undef ENDL
