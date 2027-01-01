// Only non-secret transaction identifiers can use the counter fallback.
static inline uint32_t rng_transaction(uint32_t fallback){
    uint32_t word;
    return rng_read(&word)?word^fallback:fallback;
}
