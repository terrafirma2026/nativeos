#pragma once
extern unsigned usb_volume_type(unsigned);
static const char *usb_format(unsigned k){
    unsigned t=usb_volume_type(k);
    return t==1?"FAT12":t==2?"FAT16":t==3?"FAT32":t==4?"exFAT":t==5?"NTFS":"unknown";
}
