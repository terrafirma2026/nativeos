// Keep only mount numbers in the summary. A slot can disappear and its
// address or port number can be reused by another controller.
_Static_assert(MOUNTS==X_MOUNTS+2,"USB mount paths");
static unsigned mount_revision;
static int ui_media(void){return usb_revision+mount_revision;}
static unsigned drive_summary(const XSlot *s,unsigned page,unsigned count){
    if(!s||s->cls!=USB_STORAGE||s->retiring)return count;
    unsigned row=2+count%2;
    if(count++/2!=page)return count;
    panel.drive[row]=s->port;
    panel.state[row]=s->ejected?4:s->ready?2:1;
    for(unsigned k=0;k<X_MOUNTS;k++)if(usb_disk[k]==s){
        panel.drive[row]=k+1;panel.state[row]=0;break;
    }
    return count;
}
static void refresh_devices(void){
    static unsigned revision,page,pages;
    for(unsigned i=0;i<2;i++){
        file_devices[i]=drive_view(i);
        panel.total[i]=file_devices[i].total;
        panel.available[i]=file_devices[i].available;
    }
    unsigned changed=0;
    for(unsigned k=0;k<X_MOUNTS;k++){
        const XSlot *s=usb_disk[k];
        DriveView d=s&&!s->retiring?drive_view(k+2):(DriveView){0};
        changed|=file_devices[k+2].mounted!=d.mounted;
        file_devices[k+2]=d;
    }
    // A failed filesystem close can withdraw a mount without an unplug.
    if(changed&&pages&&revision==(unsigned)ui_media()){mount_revision++;desktop_media();}
    unsigned current=ui_media();
    // Only the summary needs unmounted devices. Walk the topology once
    // on a change or page turn, never on every status tick or paint.
    unsigned next=revision==current&&pages>1?(ticks()/hz/6)%pages:0;
    if(!pages||revision!=current||page!=next){
        page=next;revision=current;
        panel.drive[2]=panel.drive[3]=panel.state[2]=panel.state[3]=0;
        unsigned count=0;
        for(unsigned j=0;j<xhost_count;j++)for(unsigned i=0;i<xhosts[j].used;i++){
            count=drive_summary(xhosts[j].slots_used[i],page,count);
        }
#ifdef BOARD_EHCI
        for(unsigned j=0;j<ehci_count;j++)count=drive_summary(eh_device(j),page,count);
#endif
        pages=count?(count+1)/2:1;
    }
    for(unsigned row=2;row<4;row++){
        panel.total[row]=panel.available[row]=0;
        if(!panel.drive[row]||(panel.state[row]&&panel.state[row]!=3))continue;
        const DriveView *d=file_devices+panel.drive[row]+1;
        panel.state[row]=!d->mounted?2:d->rw?3:0;
        panel.total[row]=d->total;
        panel.available[row]=d->available;
    }
}
