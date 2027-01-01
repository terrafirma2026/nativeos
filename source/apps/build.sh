#!/bin/bash
# Build two independent, relocation-free x86-64 applications. The OS pins
# complete objects, including their ELF metadata. Neither is linked into it.
set -euo pipefail
export LC_ALL=C
out=${1:-build}
mkdir -p "$out"
for v in 1 2; do
    obj="$out/elapsed$v.o"
    gcc -std=c11 -Wall -Wextra -Werror -O2 -m64 -mno-red-zone -ffreestanding -fpic \
        -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
        -fno-ident -fcf-protection=none -DELAPSED_VERSION="$v" -c sdk/elapsed.c -o "$obj"
done
# Validate both local objects and the independently reviewed release on
# the build host. A different compiler can produce another valid v2 pin.
check=$(mktemp)
trap 'rm -f -- "$check"' EXIT
gcc -std=c11 -O2 -Wall -Wextra -Werror -I. -DAPP_PIN_BUILD -x c -o "$check" - <<'C'
#include <stdio.h>
#include <string.h>
#include "apps/elf.h"
#include "packages/seed/elapsed_pin.h"
static int emit(const char *name,const uint8_t *bytes,unsigned length){
    AppImage image;
    if(!app_parse(bytes,length,&image))return 0;
    const NativeAppInfo *m=&image.info;
    return printf("#define %s {{%u,%u,%u,%llu,%u,%u},%u,%u}\n",name,
                  m->bytes,m->major,m->min_minor,(unsigned long long)m->required,
                  m->state_bytes,m->reserved,image.text,image.length)>0;
}
int main(int argc,char **argv){
    if(argc!=3||!emit("ELAPSED_RELEASE",elapsed_release_v2,sizeof elapsed_release_v2))return 1;
    for(int v=1;v<=2;v++){
        uint8_t bytes[APP_PAGE+1];
        FILE *file=fopen(argv[v],"rb");
        if(!file)return 1;
        unsigned n=fread(bytes,1,sizeof bytes,file);
        if(ferror(file)||fclose(file)||!emit(v==1?"ELAPSED_ONE":"ELAPSED_TWO",bytes,n))return 1;
        if(v==2&&n==sizeof elapsed_release_v2&&!memcmp(bytes,elapsed_release_v2,n)){
            puts("#define elapsed_v2 elapsed_release_v2");
            continue;
        }
        printf("static const unsigned char elapsed_v%d[]={",v);
        for(unsigned i=0;i<n;i++)printf("%s%u,",i%20?"":"\n",bytes[i]);
        puts("\n};");
    }
    return fflush(stdout)!=0;
}
C
"$check" "$out/elapsed1.o" "$out/elapsed2.o" > "$out/elapsed_pins.h"
