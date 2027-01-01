// The host formats a bounded report directly from the boot volume. No
// disk reads, addresses or packed controller structures cross into SSH.
extern int volume_space(unsigned,uint64_t *,uint64_t *);
extern int ws_ready(void);
static void storage_report(Report *r,int files){
    static const char *const phases[]={
        "not probed","PCI path","storage device path","PCI class or BAR",
        "DMA allocation","boot device identity","PCI resource","capabilities",
        "controller disable","controller enable","controller identify",
        "namespace identify","completion queue","submission queue","GPT",
        "FAT32 BPB","lab directory","Menu.efi","Native.efi"
    };
    unsigned profile=storage_profile(),stage=nv.stage;
    const BootDisk *d=&nv.vol.disk;
    if(files){
        uint64_t total,free_bytes;
        for(unsigned i=0;i<2;i++)if(volume_space(i,&total,&free_bytes)){
            SAY(i?"EFI":"Workspace");SAY(" | ");DEC(free_bytes);
            SAY(" bytes free / ");DEC(total);SAY(" bytes usable");ENDL();
        }
        SAY(storage_name());SAY(" | /workspace | ");SAY(ws_ready()?"read/write":"offline");ENDL();
        if(profile==STORAGE_LIVE)return;
    }else if(!storage_nvme()){
        SAY(profile==STORAGE_LIVE?"Live workspace runs in RAM.":"Boot storage uses SATA (AHCI). See sata.");
        ENDL();return;
    }
    if(stage!=20){
        SAY("Boot check stopped at ");
        if(profile==STORAGE_AHCI&&stage>=7&&stage<=13)SAY("SATA initialization");
        else SAY(stage<sizeof phases/sizeof *phases?phases[stage]:"unknown");
        SAY(" (stage ");DEC(stage);SAY(", code ");HEX(nv.err,1);SAY(")");ENDL();
        if(files||stage<6)return;
    }
    if(!files){
        SAY("NVMe ");HEX(nv.id&65535,4);SAY(":");HEX(nv.id>>16,4);
        SAY(" | PCI ");HEX(nv.pci>>16&255,2);SAY(":");HEX(nv.pci>>11&31,2);
        SAY(".");DEC(nv.pci>>8&7);SAY(" | NS ");DEC(nv.ns);ENDL();
        if(stage>=12){
            DEC(d->blocks*d->bytes);SAY(" bytes | ");DEC(d->bytes);
            SAY(" B sectors | ");DEC(nv.read_count);SAY(" reads at boot");ENDL();
        }
        return;
    }
    SAY("GPT #");DEC(d->part);SAY(" | FAT32 ");DEC((d->count*d->bytes)>>20);SAY(" MiB");
    if(profile==STORAGE_REFERENCE){
        SAY(" | ");DEC(d->bytes*nv.vol.spc);SAY(" B clusters | read-only boot check");ENDL();
        SAY("Menu.efi   ");DEC(nv.vol.bytes[0]);SAY(" bytes");ENDL();
        SAY("Native.efi ");DEC(nv.vol.bytes[1]);SAY(" bytes CRC32 ");HEX(nv.vol.native_crc,8);
    }
    ENDL();
}
