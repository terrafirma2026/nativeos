// Optional asynchronous source. One request supplies all eight seed words.
// Return zero on completion, a deadline while pending, UINT64_MAX on failure.
static struct {
    uint64_t (*request)(uint32_t *,uint64_t);
    void (*cancel)(void);
    volatile unsigned event;
} entropy_batch;
// The ARM network engine has one live lease. Never carry partial words
// over to another link or mix a late batch with a new request.
static struct {
    uint32_t words[8];
    unsigned used,retries,pending;
} entropy_seed;
static inline void entropy_clear(void){
    if(entropy_seed.pending)entropy_batch.cancel();
    for(unsigned i=0;i<8;i++)((volatile uint32_t *)entropy_seed.words)[i]=0;
    entropy_seed.used=entropy_seed.retries=entropy_seed.pending=0;
}
static inline uint64_t entropy_collect(uint64_t now,uint64_t rate){
    if(!entropy_seed.pending){
        while(entropy_seed.used<8&&rng_read(entropy_seed.words+entropy_seed.used))
            entropy_seed.used++;
        if(entropy_seed.used==8)return 0;
    }
    if(entropy_batch.request&&!entropy_seed.retries){
        // A full hardware block replaces any partial firmware seed.
        entropy_seed.used=0;
        uint64_t due=entropy_batch.request(entropy_seed.words,now);
        entropy_seed.pending=due&&due!=UINT64_MAX;
        if(due!=UINT64_MAX)return due;
    }
    if(hw.rng&&++entropy_seed.retries<10)return now+rate/10;
    entropy_clear();
    return UINT64_MAX;
}
// Only non-secret transaction identifiers can use the counter fallback.
static inline uint32_t rng_transaction(uint32_t fallback){
    uint32_t word;
    return rng_read(&word)?word^fallback:fallback;
}
