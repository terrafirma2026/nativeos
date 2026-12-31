// SSH has two independent sockets. Remember each Ethernet return hop
// only when the stack accepts a SYN and emits its matching SYN-ACK. SSH
// validates the key independently. Unrelated packets cannot change the hop.
typedef struct {UINT32 ip;UINT16 port;UINT8 hop[6];} TcpPath;
static TcpPath established[2],candidate_path;
void lab_listen(void){
    established[0]=established[1]=(TcpPath){0};
    candidate_path=(TcpPath){0};
}
// On relisten keep the other socket's route, even during its handshake.
void lab_keep_path(UINT32 ip,UINT16 port){
    for(unsigned i=0;i<2;i++)
        if(established[i].ip!=ip||established[i].port!=port)
            established[i]=(TcpPath){0};
}
static int tcp_input(const UINT8 *rx,UINTN n){
    int len=ipv4(rx,n,6);
    if(len<20||len>1480||!eq(rx,mac,6)||get32(rx+30)!=wired.addr||
       be16(rx+36)!=2222||!rx[26]||rx[26]>=224)return 0;
    if((rx[47]&0x17)==2){
        candidate_path.ip=get32(rx+26);
        candidate_path.port=be16(rx+34);
        cp(candidate_path.hop,rx+6,6);
    }
    return len+20;
}
static int tcp_output(UINT8 *tx,UINTN n){
    const UINT8 *ip=tx+14;
    if(n<40||n>1500||ip[0]!=0x45||ip[9]!=6||get32(ip+12)!=wired.addr||
       be16(ip+20)!=2222||!be16(ip+22))return 0;
    UINT32 dst=get32(ip+16);
    UINT16 port=be16(ip+22);
    TcpPath *path=NULL,*free_path=NULL;
    for(unsigned i=0;i<2;i++){
        if(established[i].ip==dst&&established[i].port==port)path=&established[i];
        if(!established[i].port)free_path=&established[i];
    }
    if(!path){
        if(!free_path||(ip[33]&0x17)!=0x12||
           candidate_path.ip!=dst||candidate_path.port!=port)return 0;
        path=free_path;
        *path=candidate_path;
        candidate_path=(TcpPath){0};
    }
    cp(tx,path->hop,6);cp(tx+6,mac,6);put16(tx+12,0x0800);
    return 1;
}
