// Private interpreter. Instructions and string offsets are produced in
// the same invocation from the supplied document. Never load a bytecode file.
static int nc_run(const char *source,unsigned bytes,const NcCode *code,NativeCResult *r,
                  void (*turn)(void)){
    int32_t local[NC_VARS]={0},stack[NC_DEPTH+2];
    unsigned top=0,pc=0,used=0;
    while(r->steps<NC_STEPS&&pc<code->count){
        if(turn&&r->steps&&!(r->steps&127))turn();
        NcOp ins=code->ops[pc++];
        unsigned arg=(unsigned)ins.arg;
        r->line=ins.line;r->steps++;
        if(ins.op==NC_GET||ins.op==NC_VALUE){
            if(top==NC_DEPTH+2||(ins.op==NC_GET&&arg>=NC_VARS))goto invalid;
            stack[top++]=ins.op==NC_VALUE?ins.arg:local[arg];continue;
        }
        if(ins.op==NC_JMP){pc=arg;continue;}
        if(ins.op==NC_PRINT){
            if(used){if(used==NC_OUTPUT-1)goto full;r->output[used++]=' ';}
            while(arg<bytes&&source[arg]!='"'){
                if(used==NC_OUTPUT-1)goto full;
                r->output[used++]=source[arg++];
            }
            if(arg==bytes)goto invalid;
            continue;
        }
        if(!top)goto invalid;
        int64_t b=stack[--top];
        if(ins.op==NC_SET){
            if(arg>=NC_VARS)goto invalid;
            local[arg]=(int32_t)b;continue;
        }
        if(ins.op==NC_RETURN){r->value=(int32_t)b;return 1;}
        if(ins.op==NC_JZ){if(!b)pc=arg;continue;}
        int64_t value;
        if(ins.op==NC_NEG)value=-b;
        else if(ins.op=='!')value=!b;
        else{
            if(!top)goto invalid;
            int64_t a=stack[--top];
            switch(ins.op){
            case '+': value=a+b;break;
            case '-': value=a-b;break;
            case '*': value=a*b;break;
            case '/':case '%':
                if(!b){r->error="Division by zero";return 0;}
                if(a==INT32_MIN&&b==-1)goto overflow;
                value=ins.op=='/'?a/b:a%b;break;
            case '<':value=a<b;break;
            case '>':value=a>b;break;
            case NC_LE:value=a<=b;break;
            case NC_GE:value=a>=b;break;
            case NC_EQ:value=a==b;break;
            case NC_NE:value=a!=b;break;
            default:goto invalid;
            }
        }
        if(value<INT32_MIN||value>INT32_MAX)goto overflow;
        stack[top++]=(int32_t)value;
    }
    r->error="Step limit reached";return 0;
overflow:
    r->error="Integer overflow";return 0;
full:
    r->error="Output too long";return 0;
invalid:
    r->error="Invalid instruction";return 0;
}
// Only callers with a pinned document may yield. Validation of immutable
// package data uses the compiler alone and never calls into the UI.
static inline int native_c_steps(const char *source,unsigned bytes,NativeCResult *r,
                                 void (*turn)(void)){
    NcCode code;
    return nc_compile(source,bytes,&code,r,turn)&&nc_run(source,bytes,&code,r,turn);
}
static inline int native_c_run(const char *source,unsigned bytes,NativeCResult *r){
    return native_c_steps(source,bytes,r,0);
}
