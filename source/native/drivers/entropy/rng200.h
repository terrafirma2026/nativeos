static void rng_start(void){
    uint32_t control=read32(hw.rng);
    if(control&1)return;
    // Leave a configured bit-count threshold alone. A zero limit prevents
    // a cold RNG200 from supplying even its first FIFO of random words.
    if(!read32(hw.rng+0x10))write32(hw.rng+0x10,UINT32_MAX);
    write32(hw.rng,control|1);
}
// Read available words only. A hardware failure or empty FIFO must not
// hold up link negotiation. The caller supplies a non-secret fallback.
static int rng_read(uint32_t *out){
    if(!hw.rng||(read32(hw.rng+0x18)&0xc0000020u)||!(read32(hw.rng+0x24)&255))
        return 0;
    *out=read32(hw.rng+0x20);
    return 1;
}
static uint32_t rng_transaction(uint32_t fallback){
    uint32_t word;
    return rng_read(&word)?word^fallback:fallback;
}
