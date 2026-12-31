# Portable C backends only. Paths are relative to the upstream source directories.
sodium=(crypto_core/ed25519/{core_ed25519,ref10/ed25519_ref10}.c
    crypto_hash/sha256/cp/hash_sha256_cp.c crypto_hash/sha512/cp/hash_sha512_cp.c
    crypto_onetimeauth/poly1305/{onetimeauth_poly1305,donna/poly1305_donna}.c
    crypto_scalarmult/curve25519/{scalarmult_curve25519,ref10/x25519_ref10}.c
    crypto_sign/ed25519/ref10/{keypair,open,sign}.c
    crypto_stream/chacha20/{stream_chacha20,ref/chacha20_ref}.c
    crypto_verify/verify.c sodium/utils.c)
lwip=(core/{init,def,inet_chksum,ip,mem,memp,netif,pbuf,stats,tcp,tcp_in,tcp_out,udp,dns,timeouts}.c
    core/ipv4/{ip4,ip4_addr}.c)
