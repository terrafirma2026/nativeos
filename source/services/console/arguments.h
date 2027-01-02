#pragma once
#include <string.h>
#include "commands.h"
#include "../../core/cpu/samples.h"

int file_command(const uint8_t *,unsigned,uint8_t *,unsigned *);

typedef struct {const char *p;unsigned n;} Span;
static int whitespace(char c){return c==' '||(c>=9&&c<=13&&c!=11);}
static Span token(Span *s){
    while(s->n&&whitespace(*s->p)){s->p++;s->n--;}
    unsigned n=0;
    while(n<s->n&&!whitespace(s->p[n]))n++;
    Span part={s->p,n};
    s->p+=n;s->n-=n;
    return part;
}
#define IS(s,v) ((s).n==sizeof(v)-1&&!memcmp((s).p,v,sizeof(v)-1))
#define PREFIX(s,v) ((s).n>=sizeof(v)-1&&!memcmp((s).p,v,sizeof(v)-1))
enum { UNKNOWN,CPU,ALL,FILES,HELP,QUIT,MODEL,PLATFORM };
static void core_args(Command *c,Span s){
    c->kind=CPU;c->arg=255;
    token(&s);
    Span id=token(&s),act=token(&s),mode=token(&s);
    if(!id.n||id.n>2||token(&s).n)return;
    unsigned n=0;
    for(unsigned i=0;i<id.n;i++){
        unsigned d=id.p[i]-'0';
        if(d>9)return;
        n=n*10+d;
    }
    if(IS(act,"start")){
        if(!mode.n||IS(mode,"xorshift"))c->op=JOB_PRNG;
        else if(IS(mode,"fir"))c->op=JOB_FILTER;
        else return;
    }else if(mode.n)return;
    else if(IS(act,"benchmark"))c->op=JOB_BENCH;
    else if(IS(act,"stop"))c->op=JOB_STOP;
    else if(act.n&&!IS(act,"status"))return;
    c->arg=n;
}
static int common_args(Command *c,Span s){
    if(IS(s,"ls")||PREFIX(s,"ls ")||IS(s,"cat")||PREFIX(s,"cat ")||
       IS(s,"write")||PREFIX(s,"write ")||IS(s,"save")||PREFIX(s,"save ")){
        c->kind=FILES;c->io=c->files=1;
    }else if(IS(s,"model")||PREFIX(s,"model ")){c->kind=MODEL;c->io=1;}
    else if(IS(s,"cores"))c->kind=ALL;
    else if(IS(s,"core")||PREFIX(s,"core "))core_args(c,s);
    else if(IS(s,"help")){c->kind=HELP;c->allowed=1;}
    else if(IS(s,"exit")||IS(s,"quit")){c->kind=QUIT;c->allowed=c->quit=1;}
    else return 0;
    return 1;
}
static void report(Command *c,int n){
    if(n<0)c->status=1;
    unsigned size=n<0?0u-(unsigned)n:(unsigned)n;
    c->len+=size>8192-c->len?8192-c->len:size;
}
static int file_step(Command *c,const uint8_t *line,unsigned len,uint8_t *out){
    int n=file_command(line,len,out,c->state);
    if(!n)return AGAIN;
    report(c,n>0?n-1:n);
    return DONE;
}
static int model_step(Command *c,const uint8_t *line,unsigned len,uint8_t *out){
    char args[512];
    unsigned skip=len>5?6:5;
    if(len<skip||len-skip>=sizeof args){c->status=2;return DONE;}
    len-=skip;
    for(unsigned i=0;i<len;i++)if(!(args[i]=line[skip+i])){c->status=2;return DONE;}
    args[len]=0;
    report(c,lab_model(args,out,8192,1));
    return DONE;
}
