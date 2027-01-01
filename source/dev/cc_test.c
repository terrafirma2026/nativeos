#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "cc.h"

static NativeCResult evaluate(const char *s){
    NativeCResult r;
    int ok=native_c_run(s,(unsigned)strlen(s),&r);
    assert(!!ok==!r.error&&r.steps<=NC_STEPS);
    return r;
}
static void fails(const char *s,const char *why){
    NativeCResult r=evaluate(s);
    if(!r.error||!strstr(r.error,why))fprintf(stderr,"%s: expected %s, got %s\n",s,why,r.error?r.error:"ok");
    assert(r.error&&strstr(r.error,why));
}
static int32_t returns(const char *s){
    NativeCResult r=evaluate(s);
    assert(!r.error);return r.value;
}
static void sample(const char *path){
    char input[NATIVE_C_SOURCE_MAX+1]={0};
    FILE *f=fopen(path,"rb");assert(f);
    size_t n=fread(input,1,sizeof input,f);fclose(f);
    assert(n>0&&n<sizeof input&&native_c_validate(input,(unsigned)n)&&returns(input)==55);
    char *p=strstr(input,"<= 10");assert(p);p[3]='2';
    assert(returns(input)==210);
    puts("PASS Counter source compiles to bounded C instructions, edited copy returns 210");
}
static void invalid(void){
    fails("void main(){}","main");
    fails("int main(){int x=x;}","Unknown variable");
    fails("int main(){int x=1; int x=2;}","Duplicate");
    fails("int main(){for(int j=0;j<1;j++){}return j;}","Unknown variable");
    fails("int main(){if (1) {int j=2;} return j;}","Unknown variable");
    fails("int main(){return 2147483648;}","Integer too large");
    fails("int main(){return 2147483647 + 1;}","overflow");
    fails("int main(){return -(-2147483647-1);}","overflow");
    fails("int main(){return (-2147483647-1)/-1;}","overflow");
    fails("int main(){return 123456*123456;}","overflow");
    fails("int main(){return 8%0;}","zero");
    fails("int main(){int *p=0;}","variable");
    fails("#include <unistd.h>\nint main(){}","stdio");
    fails("int main(){__asm__(\"nop\");}","Unknown variable");
    fails("int main(){return 01;}","decimal");
    fails("int main(){return 1}","semicolon");
    fails("int main(){/*","comment");
    fails("int main(){puts(\"abc);}","string");
    fails("int main(){while(1){puts(\"abc\");}}","Output");
    fails("int main(){while(1){}}","Step limit");
    fails("int main(){return 1;}garbage","Unexpected");
    fails("int main(){return !!!!!!!!!!!!!!!!!!!!!!!!!!!!!!0;}","deep");
    assert(evaluate("int main(){\n// skip\n  return 7/0;\n}").line==3);
    assert(!native_c_validate("int main(){}\0x",14));
    assert(!native_c_validate(NULL,1));
    assert(!native_c_validate("a",NATIVE_C_SOURCE_MAX+1));
    char text[2049]="int main(){int x=1;";
    for(int i=0;i<200;i++)strcat(text,"x++;");
    strcat(text,"}");
    fails(text,"Program too large");
    strcpy(text,"int main(){");
    for(int i=0;i<48;i++)strcat(text,"if(1){");
    fails(text,"Too many blocks");
    puts("PASS syntax, diagnostics, scope, pointer rejection, overflow, depth, size and step limits");
}
static void mutations(void){
    static const char program[]="int main(void){int x=0; for(int i=1;i<8;i++){x+=i;} return x;}";
    char text[sizeof program];
    for(unsigned i=0;i<sizeof program-1;i++){
        memcpy(text,program,sizeof program);
        for(unsigned c=0;c<256;c++){
            text[i]=(char)c;
            NativeCResult r;
            int ok=native_c_run(text,sizeof text-1,&r);
            assert(r.steps<=NC_STEPS&&!!ok==!r.error);
        }
    }
    for(unsigned n=0;n<sizeof program-1;n++)assert(!native_c_validate(program,n));
    puts("PASS every byte substitution and truncation of the loop fixture");
}
static unsigned checkpoints;
static void count_turn(void){checkpoints++;}
static void check_turns(void){
    NativeCResult r;
    const char *s="int main(){while(1){}}";
    assert(!native_c_steps(s,strlen(s),&r,count_turn));
    assert(checkpoints==NC_STEPS/128-1&&r.steps==NC_STEPS);
    checkpoints=0;
    char text[512]="int main(){int x=0;";
    for(unsigned i=0;i<40;i++)strcat(text,"x++;");
    strcat(text,"return x;}");
    assert(native_c_steps(text,strlen(text),&r,count_turn)&&r.value==40);
    assert(checkpoints==3); // two parser slices and one instruction slice
    puts("PASS compiler and execution checkpoints, no extra turn after instruction limit");
}
int main(int argc,char **argv){
    assert(argc==2);sample(argv[1]);invalid();mutations();check_turns();
    assert(returns("int main(){return (2+3)*8-9/4+3%2;}")==39);
    assert(returns("int main(){int a=2; /* c */ a*=4; a--; a-=3; return -a;}")==-4);
    assert(returns("int main(){int x=0;while(x<3){x++;} if(x>=4){x=99;}else{x=42;} return x;}")==42);
    assert(returns("int main(){int x=2; if(!(x!=2)){x=x*5;} return x==10;}")==1);
    assert(returns("int main(){return -2147483647-1;}")==INT32_MIN);
    assert(returns("int main(){int i=1;int a=1;for(i=2;i<=6;i++){a*=i;}return a;}")==720);
    NativeCResult result=evaluate("#include <stdio.h>\nint main(void){puts(\"Hello from Native!\");return 0;}");
    assert(!result.error&&!result.value&&!strcmp(result.output,"Hello from Native!"));
    puts("PASS int main, local variables, arithmetic, comparison, conditionals, loops, puts");
}
