// Host-only reference and timing harness. The display backing allocation
// stands in for hardware VRAM. Neither test fixtures nor oracle reads are
// part of the freestanding compositor.
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <string.h>
#include <time.h>
#define PANEL_TEST
static unsigned wake,yields,slicing,due,partial;
#define DISPLAY_WAKE() (++wake/7)
#define DISPLAY_DUE() due
#include "../../../display/strips.h"

typedef struct { Damage window,pointer; } Scene;
static unsigned calls;
static const uint32_t *draw(const void *scene,unsigned x,unsigned y,unsigned n,uint32_t *p,const uint32_t *bg){
    seed_row(p,bg,n);
    const Scene *s=scene;
    calls++;
    Damage w=s->window,c=s->pointer;
    if(y-w.y<(unsigned)w.h){
        int start=w.x-(int)x,end=start+w.w;
        if(start<0)start=0;
        if(end>(int)n)end=n;
        uint32_t ink=y-w.y<27?0x374562:0x161e2d;
        for(int j=start;j<end;j++)p[j]=ink;
    }
    if(y-c.y<(unsigned)c.h){
        for(unsigned j=0;j<n;j++)
            if(x+j-c.x<(unsigned)c.w&&x+j-c.x<=(y-c.y)*3/4)p[j]=0xfffef0;
    }
    return p;
}
static Strips tmp;
static uint32_t *background;
static void move(const Scene *a,const Scene *b){
    Damage areas[4];unsigned count=0;
    if(!a||memcmp(&a->pointer,&b->pointer,sizeof(Damage))){
        if(a)areas[count++]=a->pointer;
        areas[count++]=b->pointer;
    }
    if(!a||memcmp(&a->window,&b->window,sizeof(Damage))){
        if(a)areas[count++]=a->window;
        areas[count++]=b->window;
    }
    if(!a){areas[0]=(Damage){0,0,screen.width,screen.height};count=1;}
    if(!slicing){assert(compose_slice(&tmp,background,draw,a,b,areas,count,NULL));return;}
    StripCursor cursor={0};
    do{
        cursor.wake=DISPLAY_WAKE();
        // Pre-existing timer delivery cannot be seen by comparing IRQs.
        // The initial slice and every resumption must retain the cursor.
        StripCursor saved=cursor;
        unsigned painted=calls;
        due=1;
        assert(!compose_slice(&tmp,background,draw,a,b,areas,count,&cursor));
        assert(calls==painted&&cursor.row==saved.row&&cursor.region==saved.region&&cursor.column==saved.column);
        due=0;
        if(compose_slice(&tmp,background,draw,a,b,areas,count,&cursor))break;
        yields++;
        if(cursor.column)partial++;
        assert((cursor.row||cursor.column)&&yields<1000000);
    }while(1);
}
static void prepare(unsigned w,unsigned h,unsigned pad,const char *file){
    screen=(Display){calloc((w+pad)*h,4),w,h,w+pad,0};
    background=malloc(w*h*4);
    assert(screen.pixels&&background);
    if(file){
        FILE *f=fopen(file,"rb");
        assert(f&&fread(background,4,w*h,f)==w*h&&fgetc(f)==EOF);
        fclose(f);
    }else for(unsigned j=0;j<w*h;j++)background[j]=j*2654435761u;
}
static void release(void){free(background);free(screen.pixels);}
static void check(const Scene *a,const Scene *b){
    uint64_t expected=0;
    // Independent pixel oracle. Count once even on overlapping dirty regions.
    for(unsigned y=0;y<screen.height;y++){
        uint32_t *row=(screen.pixels+y*screen.pitch);
        for(unsigned x=0;x<screen.width;x++){
            Damage w=b->window,c=b->pointer;
            uint32_t p=background[y*screen.width+x];
            int u=(int)x-w.x,v=(int)y-w.y;
            if(u>=0&&u<w.w&&v>=0&&v<w.h)p=v<27?0x374562:0x161e2d;
            u=(int)x-c.x;v=(int)y-c.y;
            if(u>=0&&u<c.w&&v>=0&&v<c.h&&u<=3*v/4)p=0xfffef0;
            if(!a||p!=row[x])expected++;
        }
    }
    writes=calls=0;
    move(a,b);
    assert(writes==expected);
    if(a==b)assert(!calls);
    for(unsigned y=0;y<screen.height;y++){
        uint32_t *row=(screen.pixels+y*screen.pitch);
        uint32_t ref[4096];assert(screen.width<=4096);
        draw(b,0,y,screen.width,ref,background+y*screen.width);
        assert(!memcmp(row,ref,screen.width*4));
        for(unsigned x=screen.width;x<screen.pitch;x++)assert(row[x]==0);
    }
}
static void verify(unsigned w,unsigned h,const char *file){
    prepare(w,h,7,file);
    Scene a={0},empty={0};
    check(NULL,&a);check(&a,&a);
    for(int i=0;i<22;i++){
        Scene b={{(int)(i*w/20)-53,(int)(i*h/21)-19,540,303},
                 {(int)(i*w/21)-2,(int)(i*h/22),15,21}};
        check(&a,&b);a=b;
    }
    check(&a,&empty);check(&empty,&empty);
    for(unsigned y=0;y<h;y++)assert(!memcmp((screen.pixels+y*screen.pitch),background+y*w,w*4));
    release();
}
#ifdef STRIP_BENCH
static double now(void){
    struct timespec t;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID,&t);
    return t.tv_sec*1e6+t.tv_nsec/1000.;
}
static void benchmark(const char *path){
    prepare(1920,1080,0,path);
    Scene s={{460,220,640,360},{500,240,15,21}};
    move(NULL,&s);
    for(int k=0;k<2;k++){
        unsigned n=k?500:100000;
        double start=now();
        writes=0;
        for(unsigned i=0;i<n;i++){
            Scene b=s;
            b.pointer.x+=(i&1)?-4:4;
            if(k)b.window.x+=(i&1)?-4:4;
            move(&s,&b);
            s=b;
        }
        printf("%s %.3f us/update, %llu pixels written/update\n",
               k?"window+cursor":"cursor",(now()-start)/n,(unsigned long long)(writes/n));
    }
    release();
}
static void compare_only(unsigned w,unsigned h,unsigned loops,const char *file){
    prepare(1920,1080,0,file);
    uint32_t *cache=malloc(1920*1080*4);assert(cache);
    memcpy(cache,background,1920*1080*4);
    writes=0;
    double start=now();
    for(unsigned i=0;i<loops;i++){
        for(unsigned y=0;y<h;y++)
            display_span(0,y,background+y*1920,cache+y*1920,w);
        display_finish();
    }
    printf("unchanged %ux%u comparison %.3f us/update\n",w,h,(now()-start)/loops);
    assert(!writes);free(cache);
    release();
}
#endif
int main(int argc,char **argv){
    const char *file=argc>1&&strcmp(argv[1],"--alpine")==0?argv[2]:NULL;
    verify(640,360,NULL);
    slicing=1;
    verify(640,360,NULL);
    verify(1366,768,NULL);
    verify(1920,1080,file);
    assert(yields>100&&partial>100);
    slicing=0;
    puts("PASS interrupts between scanlines resume the same damage list without repeated writes");
    printf("PASS %s overlap, clipping, pitched output, idle, exact restoration and write counts. Scratch %zu B\n",
           file?"Alpine":"synthetic",sizeof tmp);
#ifdef STRIP_BENCH
    compare_only(15,21,100000,file);
    compare_only(320,90,5000,file);
    compare_only(1920,1080,300,file);
    benchmark(file);
#endif
}
