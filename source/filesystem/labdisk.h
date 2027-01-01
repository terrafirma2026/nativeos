// Fixed identity and geometry of LABDATA. Never derive a write target from
// a path, a volume label, a client request or an untrusted FAT field.
static int lab_range(uint64_t rel,unsigned n){
    return n && rel<LAB_COUNT && n<=LAB_COUNT-rel;
}
// gpt_boot already verified the primary header and table CRCs. Re-read
// the entries, check the backup and reject other overlapping partitions.
static int lab_layout(const BootDisk *d){
    static const uint8_t basic[]={0xa2,0xa0,0xd0,0xeb,0xe5,0xb9,0x33,0x44,0x87,0xc0,0x68,0xb6,0xb7,0x26,0x99,0xc7};
    const uint8_t zero_guid[16]={0};
    uint32_t want=0;
    if(d->bytes!=512 || d->blocks<LAB_FIRST+LAB_COUNT+33)return 0;
    for(unsigned copy=0;copy<2;copy++){
        uint64_t hdr=copy?d->blocks-1:1,table=copy?d->blocks-33:2;
        const uint8_t *p=d->read_one(hdr);
        if(!p||!same_bytes(p,(const uint8_t*)"EFI PART",8)||u32le(p+12)!=92||
           u64le(p+24)!=hdr||u64le(p+32)!=(copy?1:d->blocks-1)||
           u64le(p+40)>LAB_FIRST||u64le(p+48)<LAB_FIRST+LAB_COUNT-1||
           u64le(p+72)!=table||u32le(p+80)!=128||u32le(p+84)!=128)return 0;
        if(gpt_checksum(p,92)!=u32le(p+16))return 0;
        if(!copy)want=u32le(p+88);
        if(want!=u32le(p+88))return 0;
        uint32_t crc=~0u;
        for(unsigned i=0;i<32;i++){
            p=d->read_one(table+i);
            if(!p)return 0;
            crc=crc_feed(crc,p,512);
            for(unsigned j=0;j<4;j++,p+=128){
                uint64_t a=u64le(p+32),b=u64le(p+40);
                if(i==0&&j==3){
                    if(!same_bytes(p,basic,16)||!same_bytes(p+16,lab_guid,16)||
                       a!=LAB_FIRST||b!=a+LAB_COUNT-1||u64le(p+48))return 0;
                }else if(!same_bytes(p,zero_guid,16)&&
                    (a>b||(a<LAB_FIRST+LAB_COUNT&&b>=LAB_FIRST)))return 0;
            }
        }
        if(~crc!=want)return 0;
    }
    const uint8_t *bp=d->read_one(LAB_FIRST);
    return bp&&u16le(bp+510)==0xaa55&&u16le(bp+11)==512&&bp[13]==32&&
        bp[16]==2&&u32le(bp+32)==LAB_COUNT&&!u16le(bp+22)&&!u16le(bp+17);
}
