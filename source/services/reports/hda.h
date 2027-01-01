// Cached state shared with Devices. Listing audio never enables a BAR,
// starts codec discovery or allocates a stream.
static void hda_pci_line(Report *r,unsigned i){
    PciInfo p=hw_pci(i);
    SAY(p.driver?p.driver:"HD Audio");SAY(" | ");SAY(device_pci_status(p.status));
    if(p.reason){SAY(" | ");SAY(p.reason);}
}
static void hda_inventory_report(Report *r){
    unsigned found=0;
    for(unsigned i=0;i<device_count;i++){
        if((devices[i].class_rev>>16)!=0x0403)continue;
        bdf(r,devices+i);SAY(" ");hda_pci_line(r,i);ENDL();
        found++;
    }
    if(!found){SAY("HD Audio | ");SAY(hardware.pci_incomplete?"Unknown":"Absent");ENDL();}
    if(hardware.pci_incomplete){SAY("PCI inventory truncated");ENDL();}
}
