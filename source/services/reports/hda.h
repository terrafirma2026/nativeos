// Cached state shared with Devices. Listing audio never enables a BAR,
// starts codec discovery or allocates a stream.
static void hda_pci_line(Report *r,unsigned i){
    PciInfo p=hw_pci(i);
    SAY(p.driver?p.driver:"HD Audio");SAY(" | ");SAY(device_pci_status(p.status));
    if(p.reason){SAY(" | ");SAY(p.reason);}
}
static void hda_inventory_report(Report *r){
    unsigned found=0;
    for(Device *d=pci_first(PCI_MEDIA);d;d=pci_next(d)){
        if((d->class_rev>>16)!=0x0403)continue;
        bdf(r,d);SAY(" ");hda_pci_line(r,d-devices);ENDL();
        found++;
    }
    if(!found){SAY("HD Audio | ");SAY(hardware.pci_incomplete?"Unknown":"Absent");ENDL();}
    if(hardware.pci_incomplete){SAY("PCI inventory truncated");ENDL();}
}
