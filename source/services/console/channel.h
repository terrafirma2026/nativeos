// One session channel per authenticated connection. Input credit stays
// bounded even when the peer writes requests while reading our response.
typedef struct {
    SSH ssh;
    unsigned remote,window,limit,head,queued,credit;
    int eof;
    Byte queue[CREDIT];
} Channel;
static Bytes channel_begin(Channel *c,Byte type){
    Bytes p=begin(&c->ssh,type);
    word(&p,c->remote);
    return p;
}
static void channel_event(Channel *c){
    Bytes b=message(&c->ssh);
    unsigned type=byte(&b);
    require(number(&b)==0);
    switch(type){
    case 93:{
        unsigned n=number(&b);
        require(n<=UINT32_MAX-c->window);
        c->window+=n;
        break;
    }
    case 94:{
        Bytes data=string(&b);
        require(!c->eof&&data.n<=CREDIT-c->queued-c->credit);
        unsigned pos=(c->head+c->queued)%CREDIT;
        unsigned first=data.n>CREDIT-pos?CREDIT-pos:data.n;
        memcpy(c->queue+pos,data.p,first);
        memcpy(c->queue,data.p+first,data.n-first);
        c->queued+=data.n;
        break;
    }
    case 96:c->eof=1;break;
    case 98:
        string(&b);
        if(byte(&b))emit(&c->ssh,channel_begin(c,100));
        return;
    default:end_peer();
    }
    require(!b.n);
}
static unsigned channel_read(Channel *c,Byte *dst,unsigned n){
    unsigned got=0;
    while(got<n){
        if(!c->queued){
            if(c->eof)break;
            if(c->credit){
                Bytes p=channel_begin(c,93);word(&p,c->credit);
                c->credit=0;emit(&c->ssh,p);
            }
            channel_event(c);
            continue;
        }
        unsigned size=CREDIT-c->head;
        if(size>c->queued)size=c->queued;
        if(size>n-got)size=n-got;
        memcpy(dst+got,c->queue+c->head,size);
        got+=size;c->credit+=size;c->queued-=size;
        c->head=(c->head+size)%CREDIT;
    }
    return got;
}
static void channel_send(Channel *c,const void *data,unsigned n,int error){
    const Byte *src=data;
    while(n){
        while(!c->window)channel_event(c);
        unsigned count=n>c->window?c->window:n;
        if(count>c->limit)count=c->limit;
        Bytes p=channel_begin(c,error?95:94);
        if(error)word(&p,1);
        field(&p,src,count);emit(&c->ssh,p);
        src+=count;n-=count;c->window-=count;
    }
}
static void channel_exit(Channel *c,unsigned code) __attribute__((noreturn));
static void channel_exit(Channel *c,unsigned code){
    Bytes p=channel_begin(c,98);
    text(&p,"exit-status");octet(&p,0);word(&p,code);
    emit(&c->ssh,p);
    emit(&c->ssh,channel_begin(c,96));
    emit(&c->ssh,channel_begin(c,97));
    current->graceful=1;
    end_peer();
}
enum { EXEC=1,SHELL,SFTP };
static int request(Channel *c,Byte *line,unsigned *len){
    Bytes b=message(&c->ssh);
    require(byte(&b)==90&&is(string(&b),"session"));
    c->remote=number(&b);c->window=number(&b);c->limit=number(&b);
    require(c->limit&&!b.n);
    if(c->limit>CREDIT)c->limit=CREDIT;
    Bytes p=channel_begin(c,91);
    word(&p,0);word(&p,CREDIT);word(&p,CREDIT);
    emit(&c->ssh,p);
    for(;;){
        b=message(&c->ssh);
        require(byte(&b)==98&&number(&b)==0);
        Bytes name=string(&b);
        int ack=byte(&b),mode=0;
        if(is(name,"exec")){
            Bytes cmd=string(&b);
            require(!b.n);
            *len=cmd.n<=512?cmd.n:0;
            memcpy(line,cmd.p,*len);mode=EXEC;
        }else if(is(name,"shell")&&!b.n)mode=SHELL;
        else if(is(name,"subsystem")&&is(string(&b),"sftp")&&!b.n)mode=SFTP;
        if(ack)emit(&c->ssh,channel_begin(c,mode?99:100));
        if(mode)return mode;
    }
}
static void file_release(void *arg){(void)arg;ws_remote_end();}
static void close_files(void){
    if(current->role==PRIMARY&&ws_remote_active())submit(file_release,NULL);
}
typedef struct {unsigned n,cursor,first;int result;} Request;
static void file_run(void *arg){
    Request *r=arg;
    r->result=sftp_step(server->frame,r->n,&r->cursor,r->first);
}
static void sftp(Channel *c){
    unsigned first=1,budget=0;
    for(;;){
        Byte header[4],*data=server->frame;
        unsigned got=channel_read(c,header,4);
        if(!got)break;
        require(got==4);
        unsigned n=load32(header);
        require(n>=5&&n<=sizeof server->frame&&channel_read(c,data,n)==n);
        if(budget&&(data[0]==5||budget+n>32768)){pause_peer(1);budget=0;}
        Request r={n,0,first,0};
        for(;;){
            submit(file_run,&r);
            require(r.result>=0);
            if(r.result)break;
            pause_peer(1);budget=0;
        }
        first=0;
        channel_send(c,data,r.result,0);
        budget+=n+r.result<4096?4096:n+r.result;
        if(budget>=32768){pause_peer(1);budget=0;}
    }
    close_files();
    channel_exit(c,0);
}
typedef struct {Command *cmd;Byte *line,*out;unsigned n;int result;} Call;
static void command_step(void *arg){
    Call *call=arg;
    call->result=console_step(call->cmd,call->line,call->n,call->out);
}
#ifndef NATIVE_ARM64
typedef struct {Byte bytes[65];int ok;} Join;
static void provision(void *arg){
    Join *j=arg;
    j->ok=lab_wifi_join(j->bytes+1,j->bytes[0],j->bytes+33);
}
#endif
static void serve(void){
    Channel c={0};
    Byte line[512],out[8192];
    unsigned n=0;
    Peer *me=current;
    authenticate(&c.ssh);
    int mode=request(&c,line,&n);
    if(server->primary)me->role=OBSERVER;
    else{server->primary=me;me->role=PRIMARY;}
    lab_display(1);
    static const char busy[]="Primary console busy. Read only: status, net, irq, help, exit.\r\n";
    static const char hello[]="NativeOS " NATIVE_VERSION " | type help\r\n";
    if(mode==SFTP){
        if(me->role==PRIMARY)sftp(&c);
        channel_send(&c,busy,sizeof busy-1,1);channel_exit(&c,1);
    }
    if(mode==SHELL){
        if(me->role==OBSERVER)channel_send(&c,busy,sizeof busy-1,0);
        channel_send(&c,hello,sizeof hello-1,0);
    }
    for(;;){
        if(mode==SHELL){
            channel_send(&c,"lab> ",5,0);
            n=0;
            int bad=0;
            for(;;){
                Byte b;
                if(!channel_read(&c,&b,1))channel_exit(&c,0);
                if(b=='\r'||b=='\n'){
                    if(n||bad)break;
                }else if(b==8||b==127){if(n)n--;}
                else if(b>=32&&b<=126&&n<sizeof line)line[n++]=b;
                else bad=1;
            }
            if(bad)n=0;
        }
        unsigned start=0;
        while(start<n&&line[start]<=' ')start++;
        while(n>start&&line[n-1]<=' ')n--;
        Command *cmd=&me->cmd;
        *cmd=(Command){0};
        console_parse(cmd,(char *)line+start,n-start);
        if(me->role==OBSERVER&&!cmd->allowed){
            channel_send(&c,busy,sizeof busy-1,mode!=SHELL);
            if(mode!=SHELL)channel_exit(&c,1);
            continue;
        }
#ifndef NATIVE_ARM64
        if(mode==EXEC&&cmd->provision){
            Join join={0};
            if(channel_read(&c,join.bytes,65)==65&&join.bytes[0]&&join.bytes[0]<=32)
                submit(provision,&join);
            sodium_memzero(join.bytes,sizeof join.bytes);
            channel_exit(&c,!join.ok);
        }
#endif
        me->command=1;
        Call call={cmd,line+start,out,n-start,0};
        for(;;){
            if(cmd->io)submit(command_step,&call);
            else command_step(&call);
            if(call.result==DONE)break;
            pause_peer(call.result==AGAIN);
        }
        me->command=0;
        if(cmd->files)close_files();
        me->power=cmd->power;
        channel_send(&c,out,cmd->len,0);
        if(mode==EXEC||cmd->quit||cmd->power)channel_exit(&c,cmd->status);
        pause_peer(1);
    }
}
