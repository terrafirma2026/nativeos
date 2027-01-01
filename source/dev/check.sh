#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
d=$(mktemp -d)
trap 'rm -rf -- "$d"' EXIT
cc=${CC:-gcc}
"$cc" -std=c11 -Wall -Wextra -Werror -O2 -fsanitize=address,undefined \
    -fno-sanitize-recover=all -fno-omit-frame-pointer -no-pie dev/cc_test.c -o "$d/checked"
"$d/checked" dev/examples/counter.c
"$cc" -std=c11 -Wall -Wextra -Werror -O2 dev/run.c -o "$d/native-c"
"$d/native-c" dev/examples/counter.c | grep 'Returned 55'
echo 'int main(void) { while(1){} }' > "$d/limit.c"
if "$d/native-c" "$d/limit.c" 2>"$d/error"; then exit 1; fi
grep 'Step limit reached' "$d/error"
# Compile the shared PCI driver API at both pointer widths. No driver runs here.
for bits in 32 64; do
    for unit in edu pci pch sata; do
        "$cc" -m"$bits" -std=c11 -Wall -Wextra -Werror -O2 -ffreestanding -Idev/tiny/include \
            -c "dev/examples/$unit.c" -o "$d/$unit-$bits.o"
    done
done
echo "PASS PCI driver examples compile for i686 and x86-64"
# Cross-check only the built-in source fixture. Never execute caller-supplied objects.
"$cc" -std=c11 -Wall -Wextra -Werror -O2 dev/examples/counter.c -o "$d/counter"
rc=0
"$d/counter" || rc=$?
test "$rc" = 55
echo "PASS $cc and Native C return the same Counter result"
if [[ -n ${TCC:-} ]]; then
    "$TCC" -nostdlib -c dev/examples/counter.c -o "$d/counter.o"
    "$cc" -Wl,-z,noexecstack "$d/counter.o" -o "$d/tiny"
    rc=0
    "$d/tiny" || rc=$?
    test "$rc" = 55
    echo "PASS TinyCC Counter object returns 55 on host"
fi
if [[ ${NATIVE_TINYCC:-1} == 1 ]]; then bash dev/tiny/check.sh; fi
