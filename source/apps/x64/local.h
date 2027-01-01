#include "view.h"
static NxSpace nx_local;
static unsigned nx_entry;
static NxLocalMail *nx_mail(const NxSpace *s){
    return (NxLocalMail *)(s->data+NX_MAIL_OFFSET);
}
static NappResult nx_publish(const NxLocalMail *m){
    NappProgram *p=&sandbox.program;
    copy_text(p->title,sizeof p->title,m->title);
    for(unsigned i=0;i<NAPP_ROWS;i++)copy_text(p->line[i],sizeof p->line[i],m->line[i]);
    p->maximum=m->maximum;
    sandbox.state.r[0]=m->level;
    return m->after_ms?(NappResult)m->after_ms:NA_CANCEL_TIMER;
}
_Static_assert(sizeof(NativeWindow)+sizeof(NetMailbox)<=NX_MAIL_SIZE,"NW1 network extension");
static NetMailbox *nx_network(NxLocalMail *m){return (NetMailbox *)(m+1);}
static void nx_local_close(void){
    if(net_host.release)net_host.release();
    net_host.pending=net_host.subscribed=0;
    nx_release(&nx_local);
    nx_entry=0;
}
static int nx_local_event(unsigned event,unsigned age,NappResult *result){
    NxLocalMail *m=nx_mail(&nx_local);
    m->magic=m->after_ms=0;
    m->seconds=age;m->event=event;
    nx_network(m)->api=net_host.subscribed?net_host.api:NULL;
    int rc=nx_call(&nx_local,nx_entry);
    if(rc||!m->magic)return 1;
    if(!nx_valid_view(m)){terminal_line("Invalid x86-64 window reply.");return 1;}
    if(event==NW_NETWORK&&!m->after_ms){
        *result=SANDBOX_UNCHANGED;
        if(m->level==sandbox.state.r[0]&&m->maximum==sandbox.program.maximum&&
           !__builtin_memcmp(m->title,sandbox.program.title,sizeof m->title)&&
           !__builtin_memcmp(m->line,sandbox.program.line,sizeof m->line))return 0;
        nx_publish(m);
        *result=NA_KEEP_TIMER;
    }else *result=nx_publish(m);
    return 0;
}
// Validate the candidate before retiring an existing C or NAPP window.
// Its first event ran in the launching task. Subsequent events use the
// same key FIFO, alarm, render snapshot and close path as the interpreter.
static int nx_local_open(NxSpace *s,unsigned entry){
    NxLocalMail *m=nx_mail(s);
    if(!hz||!nx_valid_view(m))return 0;
    sandbox_begin();
    nx_local=*s;nx_entry=entry;
    *s=(NxSpace){0};
    sandbox.native=1;
    net_host.subscribed=!!nx_network(m)->requested;
    net_host.pending=net_host.subscribed;
    sandbox.started=ordered_time();
    if(!sandbox_rearm(nx_publish(m)))return 0;
    nav_open(APP_SANDBOX);
    return 1;
}
