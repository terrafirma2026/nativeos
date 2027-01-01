// The SSH transport borrows a bounded output buffer. Only the Store owns
// the package order, optional components and the command grammar.
int lab_store_parse(const char *s,size_t n,uint8_t *index){
    return store_parse(s,n,index);
}
int lab_store(unsigned index,unsigned op,unsigned char *dst,unsigned cap){
    int ok=!op||store_action(index,op);
    if(op)refresh_status=1;
    Report reply={dst,0,cap},*r=&reply;
    SAY(store_status);ENDL();
    for(unsigned i=0;i<STORE_ROWS;i++){
        unsigned have=store_installed(i),next=store_available(i);
        SAY(store_items[i].id);SAY(" | installed ");
        if(have){SAY("v");DEC(have);}else SAY("none");
        if(next){SAY(" | available v");DEC(next);}else SAY(" | offline");
        ENDL();
    }
    return ok?(int)r->n:-(int)r->n;
}
