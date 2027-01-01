// Synthetic catalogue records exercise both Native formats without any package files.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <crypto_sign_ed25519.h>

int native_manifest_valid(const uint8_t *,const uint8_t *);
int native_manifest_v3_valid(const uint8_t *,const uint8_t *);
void sodium_misuse(void){abort();}

static void check(size_t size,int (*accept)(const uint8_t *,const uint8_t *)){
    uint8_t seed[32]={1},pub[32],secret[64],record[416];
    size_t n=size-crypto_sign_ed25519_BYTES;
    memset(record,'A',n);
    assert(!crypto_sign_ed25519_seed_keypair(pub,secret,seed));
    assert(!crypto_sign_ed25519_detached(record+n,NULL,record,n,secret));
    assert(accept(pub,record));
    record[n-1]='B';
    assert(!accept(pub,record));
    record[n-1]='A';
    record[size-1]^=1;
    assert(!accept(pub,record));
}

int main(void){
    check(336,native_manifest_valid);
    check(416,native_manifest_v3_valid);
    puts("PASS both catalogue record formats and rejection of modified data");
}
