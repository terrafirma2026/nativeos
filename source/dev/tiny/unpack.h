// TinyCC recovery block. Bits 7..6 give the little-endian distance width.
// A zero width carries 1..64 literal bytes. Matches copy 4..67 bytes and
// may overlap their source. Both lengths must be consumed exactly.
#ifndef NATIVE_TINY_UNPACK_H
#define NATIVE_TINY_UNPACK_H
static inline int tiny_unpack(unsigned char *out,unsigned size,const unsigned char *src,unsigned n){
    if(!out||!src||!size)return 0;
    unsigned used=0;
    while(n){
        unsigned token=*src++,width=token>>6,len=(token&63)+(width?4:1);
        n--;
        if(len>size-used)return 0;
        if(!width){
            if(n<len)return 0;
            for(unsigned i=0;i<len;i++)out[used++]=*src++;
            n-=len;
        }else{
            if(n<width)return 0;
            unsigned back=0;
            for(unsigned i=0;i<width;i++)back|=(unsigned)*src++<<(8*i);
            n-=width;
            if(!back||back>used)return 0;
            for(unsigned i=0;i<len;i++){out[used]=out[used-back];used++;}
        }
    }
    return used==size;
}
#endif
