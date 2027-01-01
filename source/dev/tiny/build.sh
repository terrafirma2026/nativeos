#!/bin/bash
set -euo pipefail
out=$(realpath "$1")
dir=$(realpath dev/tiny)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
mkdir sys
for h in native network driver; do
    python3 -c 'import json,pathlib,sys;print(json.dumps(pathlib.Path(sys.argv[1]).read_text()))' \
        "$dir/include/$h.h" > "$h.inc"
done
for h in stdlib stdio string errno math fcntl setjmp time unistd sys/time sys/mman assert inttypes; do
    touch "$h.h"
done
guest(){
local target=$1
clang --target=riscv64-unknown-elf -march=rv64im -mabi=lp64 -fno-builtin -ffreestanding -mno-relax \
    -DTCC_TARGET_"$target"=1 \
    -ffunction-sections -fdata-sections -Oz -I. -I"$dir" -I"$dir/vendor" -Wall -Wno-unused-function -Wno-unused-variable -Wno-unused-but-set-variable \
    -c "$dir/guest.c" -o guest.o
ld.lld --error-limit=0 -T "$dir/guest.ld" --gc-sections guest.o -o guest.elf
llvm-objcopy -O binary guest.elf "$target.bin"
}
guest RISCV64
guest X86_64
python3 "$dir/pack.py" "$out" RISCV64.bin X86_64.bin
