// NAPP 1. Parse text into private, pointer-free instructions. No external
// bytecode, address operands, indirect jumps, native calls or allocation.
#ifndef NATIVE_NAPP_H
#define NATIVE_NAPP_H
#include <stdint.h>
enum { NAPP_SOURCE=4096,NAPP_LINE=96,NAPP_ROWS=4,NAPP_TEXT=64,NAPP_REGS=8,
       NAPP_OPS=96,NAPP_BUDGET=32,NAPP_MIN_MS=50,NAPP_MAX_MS=3600000 };
enum { NA_OPEN,NA_TIMER,NA_ENTER,NA_SPACE,NA_UP,NA_DOWN,NA_LEFT,NA_RIGHT,NA_EVENTS };
enum { NA_SET,NA_ADD,NA_SUB,NA_MUL,NA_MOD,NA_COPY,NA_SECONDS,NA_SKIP,NA_AFTER,NA_CANCEL,NA_STOP };
typedef struct { uint8_t op,reg;uint32_t value; } NappOp;
typedef struct { uint8_t first,count; } NappBlock;
typedef struct {
    char title[33],line[NAPP_ROWS][NAPP_TEXT+1];
    uint32_t maximum;
    uint8_t bar;
    NappBlock block[NA_EVENTS];
    NappOp code[NAPP_OPS];
} NappProgram;
typedef struct { uint32_t r[NAPP_REGS]; } NappState;
// A handler can leave the alarm unchanged, cancel it or request a delay.
typedef int32_t NappResult;
enum { NA_KEEP_TIMER=0, NA_CANCEL_TIMER=-1 };

static char *napp_word(char **rest){
    char *s=*rest,*word=s;
    while(*s&&*s!=' ')s++;
    if(*s)*s++=0;
    while(*s==' ')s++;
    *rest=s;
    return word;
}
static int napp_number(const char *s,uint32_t *out){
    if(!*s)return 0;
    uint32_t v=0;
    for(;*s;s++){
        unsigned d=(unsigned)(*s-'0');
        if(d>9||v>(UINT32_MAX-d)/10)return 0;
        v=v*10+d;
    }
    *out=v;
    return 1;
}
static int napp_register(const char *s,uint8_t *r){
    if(s[0]!='r'||s[1]<'0'||s[1]>'7'||s[2])return 0;
    *r=s[1]-'0';return 1;
}
static int napp_label(char *dst,unsigned cap,const char *s,int format){
    unsigned n=__builtin_strlen(s);
    if(*dst||!n||n>=cap)return 0;
    if(format)for(const char *p=s;*p;p++){
        if(*p=='}')return 0;
        if(*p!='{')continue;
        if(p[1]<'0'||p[1]>'7'||p[2]!='}')return 0;
        p+=2;
    }
    __builtin_memcpy(dst,s,n+1);
    return 1;
}
static int napp_instruction(NappOp *ins,const char *name,char *args){
    static const char *const names[]={"set","add","sub","mul","mod","copy","seconds","ifzero",
                                      "after","cancel","stop"};
    unsigned op=0;
    while(op<=NA_STOP&&__builtin_strcmp(name,names[op]))op++;
    if(op>NA_STOP)return 0;
    ins->op=op;
    if(op==NA_CANCEL||op==NA_STOP)return !*args;
    if(op==NA_AFTER)return napp_number(args,&ins->value)&&ins->value>=NAPP_MIN_MS&&ins->value<=NAPP_MAX_MS;
    if(!napp_register(napp_word(&args),&ins->reg))return 0;
    if(op==NA_SECONDS)return !*args;
    if(op==NA_COPY){
        uint8_t src;
        if(!napp_register(args,&src))return 0;
        ins->value=src;
        return 1;
    }
    if(!napp_number(args,&ins->value))return 0;
    return ins->value||(op!=NA_MOD&&op!=NA_SKIP);
}
// A nonzero return is the physical line of the first error. The caller
// only replaces the active program after a complete successful parse.
static unsigned napp_parse(NappProgram *p,const uint8_t *src,unsigned bytes){
    static const char *const events[]={"open","timer","enter","space","up","down","left","right"};
    if(!src||!bytes||bytes>NAPP_SOURCE)return 1;
    *p=(NappProgram){0};
    unsigned line=0,at=0,used=0,has_text=0,magic=0,uses_timer=0;
    uint64_t required=0; // Furthest forward skip must land within this handler.
    NappBlock *b=0;
    while(at<bytes){
        char buffer[NAPP_LINE+1];
        unsigned n=0;
        line++;
        while(at<bytes&&src[at]!='\n'){
            uint8_t ch=src[at++];
            if(ch=='\r'&&at<bytes&&src[at]=='\n')break;
            if(ch=='\t')ch=' ';
            if(ch<32||ch>126||n==NAPP_LINE)return line;
            buffer[n++]=ch;
        }
        if(at<bytes)at++;
        while(n&&buffer[n-1]==' ')n--;
        buffer[n]=0;
        char *args=buffer;
        while(*args==' ')args++;
        if(!*args||*args=='#')continue;
        if(!magic){
            if(__builtin_strcmp(args,"NAPP 1"))return line;
            magic=1;continue;
        }
        char *cmd=napp_word(&args);
        if(!__builtin_strcmp(cmd,"on")){
            unsigned e=0;
            while(e<NA_EVENTS&&__builtin_strcmp(args,events[e]))e++;
            if(e==NA_EVENTS||p->block[e].count||(b&&!b->count)||required>used)return line;
            b=p->block+e;b->first=used;
        }else if(b){
            NappOp *op=p->code+used;
            if(used==NAPP_OPS||b->count==NAPP_BUDGET||!napp_instruction(op,cmd,args))return line;
            used++;b->count++;
            if(op->op==NA_AFTER)uses_timer=1;
            if(op->op==NA_SKIP){
                uint64_t target=(uint64_t)used+op->value;
                if(target>required)required=target;
            }
        }else if(!__builtin_strcmp(cmd,"title")){
            if(!napp_label(p->title,sizeof p->title,args,0))return line;
        }else if(!__builtin_strcmp(cmd,"line")){
            uint32_t row;
            if(!napp_number(napp_word(&args),&row)||!row||row>NAPP_ROWS||
               !napp_label(p->line[row-1],sizeof p->line[0],args,1))return line;
            has_text=1;
        }else if(!__builtin_strcmp(cmd,"bar")){
            if(p->maximum||!napp_register(napp_word(&args),&p->bar)||
               !napp_number(args,&p->maximum)||!p->maximum)return line;
        }else return line;
    }
    if(!*p->title||!has_text||!b||!b->count||required>used||!p->block[NA_OPEN].count||
       (uses_timer&&!p->block[NA_TIMER].count))return line;
    return 0;
}
// No edge points backwards. Validate the execution span and each index
// again at use. A handler receives only private registers and elapsed time.
static int napp_event(const NappProgram *p,NappState *state,unsigned event,uint32_t seconds,NappResult *out){
    *out=NA_KEEP_TIMER;
    if(event>=NA_EVENTS)return -1;
    NappBlock b=p->block[event];
    unsigned pc=b.first,end=pc+b.count;
    if(end>NAPP_OPS||b.count>NAPP_BUDGET)return -1;
    while(pc<end){
        NappOp ins=p->code[pc++];
        if(ins.reg>=NAPP_REGS)return -1;
        uint32_t *r=state->r+ins.reg,v=ins.value;
        switch(ins.op){
        case NA_SET:*r=v;break;
        case NA_ADD:*r+=v;break;
        case NA_SUB:*r-=v;break;
        case NA_MUL:*r*=v;break;
        case NA_MOD:if(!v)return -1;*r%=v;break;
        case NA_COPY:if(v>=NAPP_REGS)return -1;*r=state->r[v];break;
        case NA_SECONDS:*r=seconds;break;
        case NA_SKIP:if(!v||v>end-pc)return -1;if(!*r)pc+=v;break;
        case NA_AFTER:
            if(v<NAPP_MIN_MS||v>NAPP_MAX_MS)return -1;
            *out=(NappResult)v;break;
        case NA_CANCEL:*out=NA_CANCEL_TIMER;break;
        case NA_STOP:return 1;
        default:return -1;
        }
    }
    return 0;
}
static void napp_format(char *dst,const char *s,const NappState *state){
    unsigned n=0;
    while(*s&&n<NAPP_TEXT){
        if(*s=='{'&&s[1]>='0'&&s[1]<='7'&&s[2]=='}'){
            uint32_t v=state->r[s[1]-'0'];
            char digits[10];unsigned count=0;
            do{digits[count++]='0'+v%10;v/=10;}while(v);
            while(count&&n<NAPP_TEXT)dst[n++]=digits[--count];
            s+=3;
        }else dst[n++]=*s++;
    }
    dst[n]=0;
}
#endif
