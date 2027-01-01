// The Dell 3511 has a 64-bit firmware BAR with decode initially disabled.
// Use the read-only mapping snapshot, never the Skylake-only PAT writer.
static int quz_identity(const Device *d,unsigned revision){
    return d->id==QUZ_PCI&&revision==0x02800020&&pci_read(d->key,44)==0x42a48086&&
           !(pci_read(d->key,12)&0x007f0000);
}
static int quz_reject(const char *reason){
    wifi.status=reason;
    return 0;
}
static int quz_probe(Device *d){
    if(!quz_identity(d,d->class_rev))return quz_reject("Intel A0F0 / unsupported revision");
    UINT64 base=pci_base(d,0);
    if(!d->assigned||d->length[0]<16384||!base||(base&0x3fff)||(d->bar[0]&8)||
       pci_read(d->key,0)!=d->id)return quz_reject("QuZ PCI resource unavailable");
    if(span_type(mapping_types,base,16384)!=MT_UC)return quz_reject("QuZ MMIO mapping unverified");
    UINT16 cmd=pci_read(d->key,4);
    if(cmd&5)return quz_reject("QuZ PCI already in use");
    if(!(cmd&2))pci_write16(d->key,4,cmd|2);
    volatile UINT8 *p=(volatile UINT8 *)(UINTN)base;
    if((UINT16)pci_read(d->key,4)!=(cmd|2)||mm32(p,0x28)!=0x351||mm32(p,0x9c)!=0x108110){
        if(!(cmd&2)&&pci_read(d->key,0)==d->id)pci_write16(d->key,4,cmd);
        return quz_reject("QuZ controller or RF mismatch");
    }
    wifi.regs=p;wifi.status="Intel QuZ / API 77";
    return 1;
}
