# The PC build already extracted BearSSL for HTTPS. i686 only needs its
# radio primitives, compiled without SSE or a dependency on libc.
set -eu
out=$(realpath "$1")
src=$(realpath "$2")
radio=$(realpath "$(dirname "$0")/crypto.c")
shift 2
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
gcc "$@" -I"$src/inc" -I"$src/src" -c "$radio" "$(dirname "$radio")/../../../network/digest.c" "$src"/src/{aead/ccm,mac/hmac,hash/sha1,hash/sha2small,codec/{dec,enc}32{le,be},symcipher/aes_ct{,_enc,_dec,_cbcdec,_ctrcbc}}.c
ld -m elf_i386 -r ./*.o -o "$out/radio32.o"
