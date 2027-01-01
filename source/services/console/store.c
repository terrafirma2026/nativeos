// One detached Ed25519 signature follows each fixed-size catalogue header.
#include <crypto_sign_ed25519.h>
#include <stdint.h>
static int valid(const uint8_t *root,const uint8_t *record,unsigned length){
    return crypto_sign_ed25519_verify_detached(record+length,record,length,root)==0;
}
int native_manifest_valid(const uint8_t *root,const uint8_t *record){
    return valid(root,record,336-crypto_sign_ed25519_BYTES);
}
int native_manifest_v3_valid(const uint8_t *root,const uint8_t *record){
    return valid(root,record,416-crypto_sign_ed25519_BYTES);
}
