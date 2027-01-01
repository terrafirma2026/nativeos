// Use a relocated data pointer to exercise the actual NXR1 entry. Each
// launch increments a fresh word and writes "Hi" to the output mailbox.
static void vm_nx64(void){
    const uint8_t probe[]={
        'N','X','R','1',38,0,0,0,
        0x48,0xba,0,0,1,0,0,0,0,0,           // movabs rdx, data (fixup at 10)
        0x8b,0x02,0xff,0x02,                  // eax = *data, ++*data
        0x66,0xc7,0x82,0xd0,0xff,0,0,'H','i', // output[0..1]
        0x8c,0xc9,0x83,0xe1,3,0x09,0xc8,0xc3, // return eax | (CS & 3)
        10,0
    };
    uint64_t before=available;
    int value=-1;
    const uint8_t untagged[]={0x31,0xc0,0xc3};
    if(native_x64_run(untagged,sizeof untagged,0,&value))stop("VM untagged payload");
    if(native_x64_run(probe,sizeof probe,39,&value))stop("NX64 entry bounds");
    for(unsigned i=0;i<2;i++){
        if(!native_x64_run(probe,sizeof probe,8,&value))stop(nx_reason);
        if(value||nx_busy||!same_text(nx_output,"Hi"))stop("NX64 state or mailbox");
        if(!interrupts_enabled()||identity_active()!=identity_root)stop("NX64 host state");
    }
    if(available!=before)stop("NX64 page leak");
}
