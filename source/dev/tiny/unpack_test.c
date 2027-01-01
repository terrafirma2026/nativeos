// Compare the production recovery decoder with the original build output.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "tiny.h"
#include "unpack.h"

static unsigned char image[TINY_PACKAGE_BYTES+1],original[TINY_PACKAGE_BYTES];
int main(int argc,char **argv){
    assert(argc==2);
    FILE *file=fopen(argv[1],"rb");
    assert(file&&fread(original,1,sizeof original,file)==sizeof original);
    assert(fgetc(file)==EOF&&!ferror(file)&&!fclose(file));
    assert(tiny_unpack(image,TINY_PACKAGE_BYTES,tiny_seed,sizeof tiny_seed));
    assert(!memcmp(image,original,sizeof original));
    assert(!tiny_unpack(image,TINY_PACKAGE_BYTES,tiny_seed,sizeof tiny_seed-1));
    assert(!tiny_unpack(image,TINY_PACKAGE_BYTES+1,tiny_seed,sizeof tiny_seed));
    image[TINY_PACKAGE_BYTES-1]=0xa5;
    assert(!tiny_unpack(image,TINY_PACKAGE_BYTES-1,tiny_seed,sizeof tiny_seed));
    assert(image[TINY_PACKAGE_BYTES-1]==0xa5);

    // Two literals and a distance-two match overlapping its own output.
    unsigned char block[]={1,'A','B',0x42,2,0,'!'};
    assert(tiny_unpack(image,8,block,5)&&!memcmp(image,"ABABABAB",8));
    assert(!tiny_unpack(image,8,block,sizeof block)); // trailing data
    for(unsigned i=0;i<5;i++)assert(!tiny_unpack(image,8,block,i));
    block[4]=0;assert(!tiny_unpack(image,8,block,5));
    block[4]=3;assert(!tiny_unpack(image,8,block,5));
    block[3]=0xc2;assert(!tiny_unpack(image,8,block,6));
    assert(!tiny_unpack(image,8,block,7));
    puts("PASS TinyCC package round trip, exact lengths, overlapping copies and invalid distances");
}
