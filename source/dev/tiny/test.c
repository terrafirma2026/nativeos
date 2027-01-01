// Exercise libtcc and generated RV64 instructions entirely in guest RAM.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "rv.h"
static unsigned char mem[RV_RAM];
static unsigned turns;
static NativeCResult r;
static void turn(void){turns++;}
static void run(const char *source,int expected,const char *error){
    turns=0;
    tiny_run(source,strlen(source),&r,mem,turn);
    if((error&&(!r.error||!strstr(r.error,error)))||(!error&&(r.error||r.value!=expected))){
        fprintf(stderr,"TinyCC: %s returned %d after %u steps, %s\n",
                source,r.value,r.steps,r.error?r.error:"no error");
        assert(0);
    }
    assert(r.steps<=RV_STEPS&&turns>=r.steps/4096);
}
int main(void){
    FILE *sample=fopen("dev/examples/sum.c","rb");
    assert(sample);
    char source[8193];
    size_t len=fread(source,1,sizeof source,sample);
    assert(len&&len<sizeof source&&feof(sample));
    source[len]=0;
    fclose(sample);
    run(source,29,NULL);
    assert(!strcmp(r.output,"Sum of four integers"));
    run("int main(void){return 42;}",42,NULL);
    run("int main(void){int a[]={1,2,3}; int *p=a;return p[2];}",3,NULL);
    run("int f(int x){return x<2?1:x*f(x-1);} int main(){return f(5);}",120,NULL);
    run("#define N 10\nint main(){ int s=0;for(int i=0;i<=N;i++)s+=i;return s;}",55,NULL);
    run("#include <stdio.h>\nint main(){puts(\"Guest OK\");return -7;}",-7,NULL);
    assert(!strcmp(r.output,"Guest OK"));
    run("int main(){return undeclared;}",0,"undeclared");
    run("int main(){volatile int *p=(int*)1;return *p;}",0,"memory fault");
    run("int main(){volatile int *p=(int*)0x400000;*p=4;return *p;}",0,"memory fault");
    run("int main(){while(1){}return 0;}",0,"instruction limit");
    assert(r.steps==RV_STEPS);
    run("int main(){return 123;}",123,NULL);
    assert(!r.output[0]);
    tiny_run("",8193,&r,mem,NULL);assert(r.error&&!r.steps);
    tiny_run("x",1,&r,NULL,NULL);assert(r.error&&!r.steps);
    assert(rv_div(0x8000000000000000ULL,UINT64_MAX,4)==0x8000000000000000ULL);
    assert(rv_div(13,0,4)==UINT64_MAX&&rv_div(13,0,6)==13);
    puts("PASS TinyCC RV64 guest compilation, calls, arrays, macros, puts, limits and restart");
}
