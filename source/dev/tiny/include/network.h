#ifndef NATIVE_NETWORK_H
#define NATIVE_NETWORK_H
// IPv4 addresses and ports are in host order. One owner, one event queue.
enum { NET_SLOTS=24 };
static inline unsigned net_slot(int id){return (unsigned)id&31;}
enum { NET_ACCEPT=1, NET_READ=2, NET_WRITE=4, NET_END=8, NET_ERROR=16 };
typedef struct { unsigned ip,port; } NetAddress;
typedef struct {
    int (*listen)(unsigned port);
    int (*accept)(int listener,NetAddress *peer);
    int (*connect)(unsigned ip,unsigned port);
    int (*read)(int socket,void *data,unsigned size);
    int (*write)(int socket,const void *data,unsigned size);
    int (*bind)(unsigned port);
    int (*receive)(int socket,void *data,unsigned size,NetAddress *peer);
    int (*send)(int socket,const void *data,unsigned size,unsigned ip,unsigned port);
    void (*close)(int socket);
    int (*next)(unsigned *events);
} NativeNetwork;
#ifdef NATIVE_NW1_H
// Opt in after launch validation. Existing NW1 window offsets stay unchanged.
typedef struct { unsigned requested; const NativeNetwork *api; } NetMailbox;
#define NW_NET ((volatile NetMailbox *)(__nx_mail+sizeof(NativeWindow)))
static inline const NativeNetwork *native_network(void){
    NW_NET->requested=1;
    return NW_NET->api;
}
#endif
#endif
