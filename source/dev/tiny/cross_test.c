// Execute only the fixed, reviewed inputs below in a separate test process.
// Load into ordinary address space at a base chosen by the host.
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <sys/mman.h>
#define NATIVE_X64_HOST 1
#include "rv.h"
#include "include/native.h"
#include "include/network.h"
static char http[4096];
#include "include/driver.h"
static unsigned char guest_memory[RV_RAM];
static unsigned turns;
static char output[48];
static void step(void){turns++;}
#if defined(__x86_64__)
// The NX64 entry has no Clang type descriptor at entry-8.
#ifdef __clang__
__attribute__((no_sanitize("function")))
#endif
static int call_main(unsigned char *entry){return ((int (*)(void))entry)();}
static unsigned sent,closed,turn;
static int listen_http(unsigned port){assert(port==8080);return 32;}
static int accept_http(int id,NetAddress *addr){assert(id==32&&!addr);return 33;}
static int http_next(unsigned *flags){
    *flags=turn==1?NET_ACCEPT:turn==2?NET_READ:NET_WRITE;
    return turn==1?32:33;
}
static int http_read(int id,void *p,unsigned n){
    assert(id==33&&n>=4);memcpy(p,"\r\n\r\n",4);return 4;
}
static int http_write(int id,const void *p,unsigned n){
    assert(id==33&&n>=9);
    if(!sent){assert(!memcmp(p,"HTTP/1.1",8));sent=n-9;return sent;}
    assert(n==9&&!memcmp(p,"NativeOS\n",9));return 9;
}
static void http_close(int id){assert(id==33);closed++;}
static void http_test(unsigned char *entry,NativeWindow *w){
    NetMailbox *box=(NetMailbox *)(w+1);
    assert(!call_main(entry)&&box->requested&&!box->api);
    static const NativeNetwork api={.listen=listen_http,.accept=accept_http,.next=http_next,
        .read=http_read,.write=http_write,.close=http_close};
    box->api=&api;w->event=NW_NETWORK;
    for(turn=1;turn<=3;turn++)assert(!call_main(entry)&&closed==(turn==3));
    assert(sent);
    puts("PASS TinyCC NW1 network subscription, callback ABI and partial HTTP write");
}
static void window_turn(unsigned char *entry,NativeWindow *w,unsigned event,unsigned level,
                        const char *text,unsigned after){
    unsigned seconds=w->seconds+1;
    w->magic=w->after_ms=0;
    w->event=event;w->seconds=seconds;
    assert(!call_main(entry));
    assert(w->magic==0x31574e&&w->event==event&&w->seconds==seconds);
    assert(!strcmp(w->title,"Ten ticks")&&!strcmp(w->line[0],text));
    assert(w->level==level&&w->maximum==10&&w->after_ms==after);
}
static void window_test(unsigned char *entry,NativeWindow *w){
    _Static_assert(offsetof(NativeWindow,state)==24&&offsetof(NativeWindow,title)==56&&
                   offsetof(NativeWindow,line)==89&&sizeof(NativeWindow)==352,"NW1 layout");
    assert(NW_OPEN==0&&NW_TIMER==1&&NW_ENTER==2&&NW_SPACE==3&&
           NW_UP==4&&NW_DOWN==5&&NW_LEFT==6&&NW_RIGHT==7);
    window_turn(entry,w,NW_OPEN,0,"Running",1000);
    window_turn(entry,w,NW_TIMER,1,"Running",1000);
    window_turn(entry,w,NW_SPACE,1,"Paused",0);
    window_turn(entry,w,NW_TIMER,1,"Paused",0);
    window_turn(entry,w,NW_SPACE,1,"Running",1000);
    for(unsigned i=2;i<10;i++)window_turn(entry,w,NW_TIMER,i,"Running",1000);
    window_turn(entry,w,NW_TIMER,10,"Finished",0);
    window_turn(entry,w,NW_ENTER,0,"Running",1000);
}
static void driver_turn(unsigned char *entry,NativeDriver *m,unsigned profile,unsigned event,
                        unsigned input,const char *text,int rc){
    static const char *const names[]={"","EDU BAR","PCH temperature","SATA ports","PCI SMBus"};
    m->magic=m->abi=m->profile=0;
    m->event=event;m->input=input;
    m->generation=42;m->id=0x1234;m->class_rev=0x42;
    m->op=m->value=~0u;
    memset(m->status,0xff,sizeof m->status);
    assert(call_main(entry)==rc);
    assert(m->magic==ND_MAGIC&&m->abi==ND_ABI&&m->profile==profile);
    assert(m->generation==42&&m->id==0x1234&&m->class_rev==0x42);
    assert(m->event==event&&m->input==input);
    assert(!strcmp(m->name,names[profile])&&!strcmp(m->status,text));
    if(profile==ND_EDU&&event==ND_IDENTIFY)assert(m->op==ND_IDLE&&m->value==0x11e81234);
    else assert(m->op==ND_IDLE&&!m->value);
}
static void driver_test(unsigned char *entry,NativeDriver *m,unsigned profile){
    _Static_assert(offsetof(NativeDriver,state)==40&&offsetof(NativeDriver,name)==72&&
                   offsetof(NativeDriver,status)==97&&sizeof(NativeDriver)==164,"NRD1 layout");
    NativePci *pci=(NativePci *)(m+1);
    driver_turn(entry,m,profile,ND_IDENTIFY,0,"",0);
    if(profile==ND_PCI){
        assert(pci->match.cls==0x0c0500&&pci->match.mask==0xffff00);
        pci->info.command=0;
        driver_turn(entry,m,profile,ND_ATTACH,0,"SMBus 1234:0000 rev 42  I/O off",0);
        pci->info.command=1;
        driver_turn(entry,m,profile,ND_REQUEST,0,"SMBus 1234:0000 rev 42  I/O on",0);
    }else if(profile==ND_EDU){
        memset((void *)&pci->info,0,sizeof(NativePciInfo));
        driver_turn(entry,m,profile,ND_ATTACH,0,"EDU unavailable",0);
        driver_turn(entry,m,profile,ND_REQUEST,0,"EDU unavailable",0);
    }else if(profile==ND_PCH){
        driver_turn(entry,m,profile,ND_ATTACH,185,"42.5 C",0);
        driver_turn(entry,m,profile,ND_REQUEST,100,"0.0 C",0);
        driver_turn(entry,m,profile,ND_REQUEST,400,"150.0 C",0);
        driver_turn(entry,m,profile,ND_REQUEST,401,"Sensor unavailable",0);
    }else{
        driver_turn(entry,m,profile,ND_ATTACH,0,"0 implemented ports",0);
        driver_turn(entry,m,profile,ND_REQUEST,0x80000000u,"1 implemented port",0);
        driver_turn(entry,m,profile,ND_REQUEST,0x3f,"6 implemented ports",0);
        driver_turn(entry,m,profile,ND_REQUEST,~0u,"32 implemented ports",0);
    }
    driver_turn(entry,m,profile,ND_DETACH,0,"",0);
}
#endif
static void check(const char *s,int expected,const char *error){
    NativeCResult r;
    turns=0;
    TinyImage im=tiny_x64(s,strlen(s),&r,guest_memory,step);
    assert(turns>=r.steps/4096);
    if(error){
        if(!r.error||!strstr(r.error,error)){
            fprintf(stderr,"Expected %s, got %s in %s\n",error,r.error?r.error:"success",s);
            assert(0);
        }
        assert(!im.file&&!im.length);
        return;
    }
    if(r.error)fprintf(stderr,"Error in %s at step %u: %s\n",s,r.steps,r.error);
    assert(!r.error&&im.file&&im.length>8&&im.length<=65544&&im.entry<im.length-8);
    assert(!memcmp(im.file,"NX64",4));
    unsigned entry;
    memcpy(&entry,im.file+4,4);
    assert(entry==(0x80000000u|im.entry));
    entry=im.entry;
#if defined(__x86_64__)
    unsigned char *rx=mmap(NULL,2*NX_MAX,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    assert(rx!=MAP_FAILED);
    unsigned char *rw=rx+NX_MAX;
    assert(nx_unpack(rx,im.file+8,im.length-8,entry));
    assert(!mprotect(rx,65536,PROT_READ|PROT_EXEC));
    int got=0;
    if(s==http)http_test(rx+entry,(NativeWindow *)(rw+0xfe00));
    else if(s==tiny_window_demo)window_test(rx+entry,(NativeWindow *)(rw+0xfe00));
    else if(s==tiny_driver_edu||s==tiny_driver_pch||s==tiny_driver_sata||s==tiny_driver_pci)
        driver_test(rx+entry,(NativeDriver *)(rw+0xfe00),
                    s==tiny_driver_edu?ND_EDU:s==tiny_driver_pch?ND_PCH:s==tiny_driver_sata?ND_SATA:ND_PCI);
    else got=call_main(rx+entry);
    memcpy(output,rw+65536-sizeof output,sizeof output);
    assert(!output[47]);
    if(got!=expected)fprintf(stderr,"Expected %d, got %d in %s\n",expected,got,s);
    assert(got==expected);
    assert(!munmap(rx,2*NX_MAX));
#else
    (void)expected;
#endif
}
int main(void){
    FILE *src=fopen("dev/examples/http.c","rb");
    assert(src&&fread(http,1,sizeof http,src)<sizeof http&&feof(src));
    fclose(src);
    check(http,0,NULL);
    NativeCResult rv;
    static const char requires_window[]="#include <native.h>\nint main(void){return 17;}";
    tiny_run(requires_window,sizeof requires_window-1,&rv,guest_memory,NULL);
    assert(rv.error);
    tiny_run(tiny_driver_edu,sizeof tiny_driver_edu-1,&rv,guest_memory,NULL);
    assert(rv.error);
    check(tiny_driver_edu,0,NULL);
    check(tiny_driver_pch,0,NULL);
    check(tiny_driver_sata,0,NULL);
    check(tiny_driver_pci,0,NULL);
    check("#include <driver.h>\nint main(void){"
          "driver_bind(ND_USB,\"USB stream\");driver_match(0x1d50,0x1235);"
          "ND_USB_DATA->mask=168;"
          "if(!driver_usb_queue(129,0,64,1)||!driver_usb_queue(131,0,3072,2))return 1;"
          "if(driver_usb_queue(132,0,1,3)||driver_usb_queue(129,65535,64,4))return 2;"
          "if(!driver_usb_alternate(1,1,7)||driver_usb_cancel(129,8))return 3;"
          "return ND_USB_DATA->queue[1].tag!=2||ND_USB_DATA->count!=2;}",0,NULL);
    check("#include <driver.h>\n#include <driver.h>\nint main(void){"
          "driver_bind(ND_EDU,\"1234567890123456789012345\");"
          "driver_status(\"Line1\\nLine2\");"
          "return ND_MAIL->name[24]||ND_MAIL->name[23]!='4'||ND_MAIL->status[5]!=' ';}",0,NULL);
    check(tiny_window_demo,0,NULL);
    check("#include <native.h>\n#include <native.h>\nint main(){"
          "native_window(\"01234567890123456789012345678901x\");"
          "native_line(3,\"one\\ntwo\");native_line(4,\"ignored\");"
          "native_after(42);if(NW_MAIL->after_ms!=50)return 1;"
          "native_after(3600001);if(NW_MAIL->after_ms!=3600000)return 2;"
          "native_after(0);native_bar(6,5);"
          "return NW_MAIL->after_ms||NW_MAIL->level!=5||NW_MAIL->line[3][3]!=' '||"
          "NW_MAIL->title[32]||NW_MAIL->title[31]!='1'||native_seconds();}",0,NULL);
    check("char big[65025]; int main(){return big[0];}",0,"private data limit");
    check("int main(void){return 42;}",42,NULL);
    check("int square(int x){return x*x;} int main(void){return square(9);}",81,NULL);
    check("int fact(int x){return x<2?1:x*fact(x-1);} int main(){return fact(6);}",720,NULL);
    check("int main(){int a[]={1,2,3}; int *p=a; return p[2];}",3,NULL);
    check("int a=41; int *p=&a; int f(int n){return n+1;} int (*op)(int)=f; int main(){return op(*p);}",42,NULL);
    check("int x=35,y; int main(){y+=7; return x+=y;}",42,NULL);
    check("int (*f)(int); int add(int n){return n+3;} int main(){f=add;return f(-10);}",-7,NULL);
    check("int main(){const char *s=\"Native\";return s[1];}",'a',NULL);
    check("#include <stdio.h>\n#include <string.h>\n#include <stdint.h>\nint main(){char a[16];"
          "memset(a,0,sizeof a);memcpy(a,\"test\",4);memmove(a+1,a,4);puts(a);"
          "return (uint8_t)strlen(a);}",5,NULL);
#if defined(__x86_64__)
    assert(!strcmp(output,"ttest"));
#else
    (void)output;
#endif
    check("struct big { int a[40]; }; int main(){struct big x={{3,6}};struct big y=x;"
          "return y.a[0]+y.a[1]+y.a[39];}",9,NULL);
    check("#define M 10\nint main(){int s=0;for(int i=0;i<=M;i++)s+=i;return s;}",55,NULL);
    check("int main(){return nope;}",0,"nope");
    check("int no_entry(){return 6;}",0,"main");
    check("int main;",0,"main");
    check("extern int hello(); int main(){return hello();}",0,"hello");
    check("char big[70000]; int main(){return big[123];}",0,"64 KiB");
    check("int main(){return 23;}",23,NULL);
    puts("PASS TinyCC x86-64 compiler, NX64, NW1 window, NRD1 drivers, functions, data and diagnostics");
}
