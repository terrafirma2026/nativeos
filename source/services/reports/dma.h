// Both local and SSH commands use this snapshot. Only a complete, exact
// selector reaches op 1..12. Status is read-only and never changes placement.
static int dma_report(Report *r,unsigned op){
    uint64_t v[18];
    int rc=lab_dma(op,v);
    if(rc!=1){
        SAY(rc==-1?"Queues busy. Retry after I/O completes.\r\n":
            rc==-2?"Queue faulted. Check dma for status.\r\n":
                   "NVMe queue unavailable.\r\n");
        return -(int)r->n;
    }
    SAY("Workspace NVMe reads | ");
    if(!v[1])SAY("unavailable");
    else{
        SAY("core ");DEC(v[0]);SAY(" default | desktop ");DEC(v[16]);
        SAY(" | remote ");DEC(v[17]);
    }
    ENDL();
    for(unsigned i=0;i<4;i++){
        unsigned bit=1u<<i;
        SAY("Core ");DEC(i);
        if(!(v[1]&bit)&&!(v[2]&bit)){SAY(" | unavailable\r\n");continue;}
        SAY(" | Q");DEC(v[4+i]);
        SAY((v[2]&bit)?" | faulted":(v[3]&bit)?" | busy":" | ready");
        SAY(" | IRQ ");DEC(v[8+i]);SAY(" | reads ");DEC(v[12+i]);ENDL();
    }
    return (int)r->n;
}
