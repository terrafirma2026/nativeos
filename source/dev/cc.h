// Native C subset. Compile only user text to private stack instructions.
// No external bytecode, host address, function pointer or machine code is accepted.
#ifndef NATIVE_C_SUBSET_H
#define NATIVE_C_SUBSET_H
#include <stdint.h>
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("Os")
#endif
#define NATIVE_C_SOURCE_MAX 2048
enum { NC_OPS=256, NC_VARS=16, NC_DEPTH=16, NC_STEPS=4096, NC_OUTPUT=48 };
enum { NC_NAME=256, NC_VALUE, NC_STRING, NC_LE, NC_GE, NC_EQ, NC_NE,
       NC_INC, NC_DEC, NC_ADD, NC_SUB, NC_MUL, NC_GET, NC_SET, NC_JZ,
       NC_JMP, NC_RETURN, NC_NEG, NC_PRINT };
typedef struct { int32_t arg;uint16_t line,op; } NcOp;
typedef struct { NcOp ops[NC_OPS];unsigned count; } NcCode;
typedef struct { unsigned pos,len; } NcName;
typedef struct {
    const char *source;
    unsigned length,at,line,token,depth,locals;
    int32_t value;
    NcName name,var[NC_VARS];
    const char *error;
    NcCode *code;
    void (*turn)(void);
    unsigned tokens;
} NcParser;
typedef struct {
    const char *error;
    unsigned line,steps;
    int32_t value;
    char output[NC_OUTPUT];
} NativeCResult;

static int nc_error(NcParser *p,const char *s){
    if(!p->error)p->error=s;
    return 0;
}
static int nc_char(NcParser *p,unsigned i){
    return i<p->length?(unsigned char)p->source[i]:0;
}
static int nc_alpha(int c){return (c>='A'&&c<='Z')||(c>='a'&&c<='z')||c=='_';}
static int nc_digit(int c){return c>='0'&&c<='9';}
static int nc_is(NcParser *p,const char *word){
    return p->token==NC_NAME&&p->name.len==__builtin_strlen(word)&&
           !__builtin_memcmp(p->source+p->name.pos,word,p->name.len);
}
static void nc_next(NcParser *p){
    p->token=0;
    if(p->error)return;
    if(p->turn&&!(++p->tokens&63))p->turn();
    int c,n;
    for(;;){
        c=nc_char(p,p->at);n=nc_char(p,p->at+1);
        if(c==' '||c=='\t'||c=='\n'||c=='\r'){
            p->line+=c=='\n';p->at++;
        }else if(c=='/'&&n=='/'){
            while(p->at<p->length&&p->source[p->at]!='\n')p->at++;
        }else if(c=='/'&&n=='*'){
            p->at+=2;
            while(p->at+1<p->length&&(p->source[p->at]!='*'||p->source[p->at+1]!='/'))
                p->line+=p->source[p->at++]=='\n';
            if(p->at+1>=p->length){nc_error(p,"Unclosed comment");return;}
            p->at+=2;
        }else break;
    }
    if(p->at==p->length)return;
    unsigned start=p->at++;
    if(nc_alpha(c)){
        while(nc_alpha(nc_char(p,p->at))||nc_digit(nc_char(p,p->at)))p->at++;
        p->name=(NcName){start,p->at-start};p->token=NC_NAME;return;
    }
    if(nc_digit(c)){
        if(c=='0'&&nc_digit(n)){nc_error(p,"Only decimal literals");return;}
        int64_t number=c-'0';
        while(nc_digit(nc_char(p,p->at))){
            number=10*number+p->source[p->at++]-'0';
            if(number>INT32_MAX){nc_error(p,"Integer too large");return;}
        }
        p->value=(int32_t)number;p->token=NC_VALUE;return;
    }
    if(c=='"'){
        while(p->at<p->length&&p->source[p->at]!='"'){
            int k=p->source[p->at++];
            if(k<' '||k>126||k=='\\'){nc_error(p,"Use plain text in puts");return;}
        }
        if(p->at==p->length){nc_error(p,"Unclosed string");return;}
        p->value=(int32_t)(start+1);p->at++;p->token=NC_STRING;return;
    }
    if(n=='='){
        unsigned pair=c=='='?NC_EQ:c=='!'?NC_NE:c=='<'?NC_LE:c=='>'?NC_GE:
                      c=='+'?NC_ADD:c=='-'?NC_SUB:c=='*'?NC_MUL:0;
        if(pair){p->token=pair;p->at++;return;}
    }
    if(c==n&&(c=='+'||c=='-')){p->token=c=='+'?NC_INC:NC_DEC;p->at++;return;}
    p->token=c;
}
static int nc_take(NcParser *p,unsigned token){
    if(p->token!=token)return 0;
    nc_next(p);return 1;
}
static int nc_word(NcParser *p,const char *s){
    if(!nc_is(p,s))return 0;
    nc_next(p);return 1;
}
static int nc_need(NcParser *p,unsigned token){
    return nc_take(p,token)||nc_error(p,"Expected punctuation");
}
static int nc_emit(NcParser *p,unsigned op,int32_t arg,unsigned line){
    if(p->code->count>=NC_OPS)return nc_error(p,"Program too large");
    p->code->ops[p->code->count++]=(NcOp){arg,(uint16_t)line,(uint16_t)op};
    return 1;
}
static int nc_local(NcParser *p){
    for(unsigned i=0;i<p->locals;i++){
        NcName v=p->var[i];
        if(v.len==p->name.len&&!__builtin_memcmp(p->source+v.pos,p->source+p->name.pos,v.len))
            return (int)i;
    }
    return -1;
}
static unsigned nc_precedence(unsigned op){
    if(op=='*'||op=='/'||op=='%')return 4;
    if(op=='+'||op=='-')return 3;
    if(op=='<'||op=='>'||op==NC_LE||op==NC_GE)return 2;
    return op==NC_EQ||op==NC_NE;
}
static int nc_expr(NcParser *p,unsigned min,unsigned depth){
    if(depth>=NC_DEPTH)return nc_error(p,"Expression too deep");
    unsigned tok=p->token,line=p->line;
    if(tok==NC_VALUE||tok==NC_NAME){
        int32_t arg=tok==NC_NAME?nc_local(p):p->value;
        if(tok==NC_NAME&&arg<0)return nc_error(p,"Unknown variable");
        if(!nc_emit(p,tok==NC_NAME?NC_GET:NC_VALUE,arg,line))return 0;
        nc_next(p);
    }else if(nc_take(p,'(')){
        if(!nc_expr(p,1,depth+1)||!nc_need(p,')'))return 0;
    }else if(tok=='-'||tok=='!'||tok=='+'){
        nc_next(p);
        if(!nc_expr(p,5,depth+1))return 0;
        if(tok!='+'&&!nc_emit(p,tok=='-'?NC_NEG:'!',0,line))return 0;
    }else return nc_error(p,"Expected integer expression");
    unsigned prec;
    while((prec=nc_precedence(p->token))>=min){
        tok=p->token;line=p->line;nc_next(p);
        if(!nc_expr(p,prec+1,depth+1)||!nc_emit(p,tok,0,line))return 0;
    }
    return 1;
}
// Every local is initialized, and every statement leaves the operand stack empty.
static int nc_assignment(NcParser *p,int declaration){
    unsigned line=p->line;
    if(p->token!=NC_NAME||nc_is(p,"int")||nc_is(p,"if")||nc_is(p,"for")||
       nc_is(p,"while")||nc_is(p,"return")||nc_is(p,"else")||nc_is(p,"puts"))
        return nc_error(p,"Expected variable name");
    int slot=nc_local(p);
    NcName name=p->name;
    nc_next(p);
    if(declaration&&(slot>=0||p->locals==NC_VARS))return nc_error(p,"Duplicate or too many locals");
    if(!declaration&&slot<0)return nc_error(p,"Unknown variable");
    unsigned op=p->token;
    if(declaration||op=='='){
        if(!nc_need(p,'=')||!nc_expr(p,1,0))return 0;
        if(declaration){slot=(int)p->locals;p->var[p->locals++]=name;}
    }else{
        nc_next(p);
        if(!nc_emit(p,NC_GET,slot,line))return 0;
        if(op==NC_INC||op==NC_DEC){
            if(!nc_emit(p,NC_VALUE,1,line))return 0;
        }else if(op==NC_ADD||op==NC_SUB||op==NC_MUL){
            if(!nc_expr(p,1,0))return 0;
        }else return nc_error(p,"Expected assignment");
        if(!nc_emit(p,op==NC_MUL?'*':op==NC_SUB||op==NC_DEC?'-':'+',0,line))return 0;
    }
    return nc_emit(p,NC_SET,slot,line);
}
static int nc_block(NcParser *p);
static int nc_control(NcParser *p,int loop,int counted){
    NcCode *code=p->code;
    unsigned locals=p->locals,line=p->line;
    nc_next(p);
    if(!nc_need(p,'('))return 0;
    if(counted&&(!nc_assignment(p,nc_word(p,"int"))||!nc_need(p,';')))return 0;
    unsigned test=code->count;
    if(!nc_expr(p,1,0))return 0;
    unsigned quit=code->count;
    if(!nc_emit(p,NC_JZ,0,line))return 0;
    if(counted){
        if(!nc_need(p,';'))return 0;
        unsigned body=code->count;
        if(!nc_emit(p,NC_JMP,0,line)||!nc_assignment(p,0)||!nc_emit(p,NC_JMP,test,line))return 0;
        test=body+1;
        code->ops[body].arg=code->count;
    }
    if(!nc_need(p,')')||!nc_block(p))return 0;
    if(loop){
        if(!nc_emit(p,NC_JMP,test,line))return 0;
    }else if(nc_word(p,"else")){
        unsigned skip=code->count;
        if(!nc_emit(p,NC_JMP,0,line))return 0;
        code->ops[quit].arg=code->count;quit=skip;
        if(!nc_block(p))return 0;
    }
    code->ops[quit].arg=code->count;
    p->locals=locals;return 1;
}
static int nc_block(NcParser *p){
    if(p->depth++>=NC_DEPTH)return nc_error(p,"Too many blocks");
    unsigned locals=p->locals;
    if(!nc_need(p,'{'))return 0;
    while(!nc_take(p,'}')){
        unsigned line=p->line;
        int counted=nc_is(p,"for"),loop=counted||nc_is(p,"while");
        if(loop||nc_is(p,"if")){
            if(!nc_control(p,loop,counted))return 0;
            continue;
        }
        if(nc_word(p,"return")){
            if(!nc_expr(p,1,0)||!nc_emit(p,NC_RETURN,0,line))return 0;
        }else if(nc_word(p,"puts")){
            if(!nc_need(p,'(')||p->token!=NC_STRING)return nc_error(p,"Expected puts string");
            if(!nc_emit(p,NC_PRINT,p->value,line))return 0;
            nc_next(p);
            if(!nc_need(p,')'))return 0;
        }else if(!nc_assignment(p,nc_word(p,"int")))return 0;
        if(!nc_take(p,';'))return nc_error(p,"Expected semicolon");
    }
    p->locals=locals;p->depth--;return 1;
}
static int nc_compile(const char *source,unsigned bytes,NcCode *code,NativeCResult *result,
                      void (*turn)(void)){
    *result=(NativeCResult){.line=1};
    code->count=0;
    if(!source||!bytes||bytes>NATIVE_C_SOURCE_MAX){result->error="Use 1 to 2048 bytes";return 0;}
    for(unsigned i=0;i<bytes;i++){
        unsigned char c=source[i];
        if((c<32&&c!='\t'&&c!='\n'&&c!='\r')||c>126){result->error="Use ASCII source";return 0;}
    }
    NcParser p={.source=source,.length=bytes,.line=1,.code=code,.turn=turn};
    nc_next(&p);
    if(nc_take(&p,'#')&&(!nc_word(&p,"include")||!nc_need(&p,'<')||!nc_word(&p,"stdio")||
       !nc_need(&p,'.')||!nc_word(&p,"h")||!nc_need(&p,'>')))nc_error(&p,"Only <stdio.h> is supported");
    if(!nc_word(&p,"int")||!nc_word(&p,"main")||!nc_take(&p,'('))nc_error(&p,"Use int main(void)");
    nc_word(&p,"void");
    if(!p.error&&nc_need(&p,')')&&nc_block(&p)&&!p.error){
        if(p.token)nc_error(&p,"Unexpected text after main");
        else if(nc_emit(&p,NC_VALUE,0,p.line)&&nc_emit(&p,NC_RETURN,0,p.line))return 1;
    }
    result->line=p.line;result->error=p.error?p.error:"Invalid program";
    return 0;
}
static inline int native_c_validate(const char *source,unsigned bytes){
    NcCode code;NativeCResult result;
    return nc_compile(source,bytes,&code,&result,0);
}
#include "vm.h"
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
#endif
