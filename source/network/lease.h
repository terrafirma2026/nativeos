// The wired client accepts a late ACK during the three-second retry gap.
// A link change discards the transaction, route and retry history together.
static void forget_lease(void){
    wired=(IPv4Lease){.phase=NET_LINK};
}
static void dhcp_step(UINT64 now,const UINT8 *rx,UINTN size){
    if(wired.phase==NET_LINK||(wired.phase==NET_RETRY&&(int64_t)(now-wired.deadline)>=0))
        lease_begin(&wired,lease_id(now),!wired.direct);
    else if(size)lease_reply(rx,size,mac,&wired);
    if(wired.phase==NET_ONLINE||wired.phase==NET_RETRY)return;
    int due=lease_retry(&wired,now,hz,LEASE_WIRED);
    if(!due)return;
    UINT8 *tx=due>0?tx_buffer():0;
    if(!tx||!send(lease_request(tx,mac,&wired))){
        wired.phase=NET_RETRY;
        wired.deadline=now+3*hz;
    }
}
