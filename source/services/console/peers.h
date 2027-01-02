// SSH owns its listener and peer continuations, never the network lifetime.
#include <crypto_hash_sha256.h>
#include <crypto_sign_ed25519.h>
#include <crypto_scalarmult_curve25519.h>
#include <crypto_onetimeauth_poly1305.h>
#include "version.h"
#include "../../core/continuation.h"
#include "commands.h"

void lab_listen(void);
void lab_keep_path(uint32_t,uint16_t);
void lab_display(uint32_t);
void lab_reboot(void);
void lab_poweroff(void);
#include "offload.h"
int lab_wifi_join(const uint8_t *,size_t,const uint8_t *);
int ws_remote_active(void);
void ws_remote_end(void);

#include "ssh.h"
#include "clear.h"
#include "channel.h"

static err_t accept_peer(void *ctx,struct tcp_pcb *pcb,err_t err){
    (void)ctx;
    if(!pcb||err!=ERR_OK)return ERR_VAL;
    for(unsigned i=0;i<2;i++){
        Peer *p=server->peer+i;
        if(p->active)continue;
        attach(&p->stream,pcb);
        p->started=lab_time();
        p->active=p->again=1;
        p->sp=io_frame_pages(p->stack,STACK_PAGES,serve);
        return ERR_OK;
    }
    tcp_abort(pcb);
    return ERR_ABRT;
}
#ifdef NATIVE_INT8
#include "../../core/timers/ordered.h"
uint64_t peer_release_start,peer_clear_start,peer_clear_end;
#endif
static void release_peer(Peer *p){
#ifdef NATIVE_INT8
    peer_release_start=ordered_time();
#endif
#ifndef NATIVE_ARM64
    unsigned power=p->power;
#endif
    detach(&p->stream,0);
    if(server->primary==p)server->primary=NULL;
    Peer *other=server->peer+(p==server->peer);
    if(!other->role)lab_display(0);
    struct tcp_pcb *q=other->stream.pcb;
    if(!q){
        for(q=tcp_active_pcbs;q;q=q->next)
            if(q->local_port==2222&&q->state==SYN_RCVD)break;
    }
    lab_keep_path(q?lwip_ntohl(q->remote_ip.addr):0,q?q->remote_port:0);
#ifdef NATIVE_INT8
    peer_clear_start=ordered_time();
#endif
    ssh_clear(p,sizeof *p);
#ifdef NATIVE_INT8
    peer_clear_end=ordered_time();
#endif
#ifndef NATIVE_ARM64
    if(power==1)lab_reboot();
    if(power==2)lab_poweroff();
#endif
}
static void run_peer(Peer *p){
    if(!p||!p->active)return;
    uint64_t now=lab_time(),end=p->started+(p->role?900000:20000);
    p->again=0;
    Stream *s=&p->stream;
    if(!p->finished&&s->pcb&&!s->eof&&now<end){
        deadline(end);
        // The suspended command cannot progress while its I/O owns the
        // borrowed stack. Consume the completion before switching back.
        if(!offload_ready(&p->pending))return;
        current=p;
        io_switch(&p->sp);
        current=NULL;
        if(*p->stack!=IO_GUARD)lab_fault();
        if(!p->finished)return;
    }
    // TCP FIN, reset, expiry and normal exit share a single teardown.
    // The remote I/O stack may still own a pointer into this session.
    p->finished=1;
    if(!offload_ready(&p->pending))return;
    if(p->command){console_cancel(&p->cmd);p->command=0;}
    if(p->role==PRIMARY&&ws_remote_active()){
        offload_start(&p->pending,file_release,NULL);p->again=1;
        return;
    }
    if(!p->closing)p->closing=now+2000;
    // A client can send EOF and CHANNEL_CLOSE after receiving the status.
    // Account for those bytes before closing the TCP receive window.
    if(s->input&&s->pcb){
        tcp_recved(s->pcb,s->input->tot_len-s->offset);
        pbuf_free(s->input);s->input=NULL;s->offset=0;
    }
    if(s->pcb&&!s->eof&&(s->pcb->unacked||s->pcb->unsent||p->graceful)&&now<p->closing){
        deadline(p->closing);return;
    }
    release_peer(p);
}
static int runnable(void){
    return server&&(server->peer[0].again||server->peer[1].again);
}

static struct tcp_pcb *ssh_listener;
static int ssh_listen(int enabled){
    if(!enabled){
        if(ssh_listener){tcp_close(ssh_listener);ssh_listener=NULL;lab_listen();}
        return 1;
    }
    struct tcp_pcb *pcb=tcp_new();
    if(!pcb)return 0;
    if(tcp_bind(pcb,&nic.ip_addr,2222)==ERR_OK)
        ssh_listener=tcp_listen_with_backlog(pcb,2);
    if(!ssh_listener){tcp_close(pcb);return 0;}
    lab_listen();lab_display(0);tcp_accept(ssh_listener,accept_peer);
    return 1;
}
static void ssh_start(Server *state,const Byte *keys){
    server=state;
    memcpy(state->client,keys+32,32);
    if(crypto_sign_ed25519_seed_keypair(state->pub,state->host,keys))lab_fault();
    if(!net_host.paused&&!ssh_listen(1))net_host.paused=1;
}
static void ssh_stop(void){
    ssh_listen(0);
    for(unsigned i=0;i<2;i++){
        Peer *p=server->peer+i;
        offload_drain(&p->pending);
        if(p->command)console_cancel(&p->cmd);
        detach(&p->stream,1);
    }
    if(ws_remote_active())ws_remote_end();
    ssh_clear(server,sizeof *server);
    server=NULL;
}

static int ssh_step(void){
    if(!server||!ssh_listener)return 0;
    run_peer(server->peer);
    run_peer(server->peer+1);
    return server->primary&&!runnable();
}
static int ssh_sync(void){
    if(!server)return 0;
    int enabled=!net_host.paused;
    if(enabled==(ssh_listener!=NULL))return runnable();
    if(!ssh_listen(enabled))net_host.paused=1;
    return 1;
}
