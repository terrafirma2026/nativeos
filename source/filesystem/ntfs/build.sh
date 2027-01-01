#!/bin/bash
set -euo pipefail
here=$(cd "$(dirname "$0")"; pwd)
out=$(realpath -m "$1")
case ${2:-x86_64} in
    x86_64) arch="-m64 -mno-red-zone"; emulation=elf_x86_64 ;;
    i686) arch="-m32 -march=i686 -mno-sse -mno-sse2 -D_FILE_OFFSET_BITS=64"; emulation=elf_i386 ;;
    *) echo "Unknown NTFS target" >&2; exit 2 ;;
esac
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
src="$here/ntfs-3g-2026.12.17.tar.gz"
echo "dc40c20fbfc559629155980c58e71e3565a127775129715e765e6ec940f5b774  $src" | sha256sum -c -
tar xzf "$src" --strip-components=1
cp "$here/config.h" .
export CFLAGS="-I. -Iinclude/ntfs-3g -DHAVE_CONFIG_H -ffreestanding -fno-stack-protector $arch -fpic -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -Wno-address-of-packed-member -Os -fno-strict-aliasing -fwrapv"
# readdir resumes inside a bitmap byte. Begin at that bit, or an
# earlier block's allocation bit can be mistaken for one past the end.
sed -i 's/^\tbmp_buf_pos = 0;$/\tbmp_buf_pos = bmp_pos \& 7;/' libntfs-3g/dir.c
sed -i "/^static int use_utf8 = 1/i #undef MB_CUR_MAX" libntfs-3g/unistr.c
printf '%s\0' libntfs-3g/{acls,attrib,attrlist,bitmap,bootsect,cache,collate,compat,compress,device,dir,ea,efs,index,inode,lcnalloc,logfile,mft,misc,mst,object_id,reparse,runlist,security,unistr}.c | xargs -0 -n1 -P6 bash -c 'gcc $CFLAGS -c "$0"'
gcc $CFLAGS -Wall -Wextra -Wno-unused-parameter -c "$here/adapter.c" "$here/port.c"
ld -m "$emulation" -r -o all.o ./*.o
# Keep libc calls private even when linked into the hosted test harness.
cat >names <<'MAP'
__errno_location n_errno
calloc n_calloc
malloc n_malloc
realloc n_realloc
free n_free
clock_gettime n_time
strdup n_strdup
strlen n_strlen
strncmp n_strncmp
strerror n_error
ffs n_ffs
gnu_dev_major n_major
gnu_dev_minor n_minor
MAP
objcopy --redefine-syms=names all.o renamed.o
# Relink to resolve the renamed imports before localizing internal symbols.
ld -m "$emulation" -r -o linked.o renamed.o
roots="-u nt_mount -u nt_unmount -u nt_open -u nt_close -u nt_io -u nt_stat -u nt_next -u nt_cursor -u nt_change -u nt_space"
objcopy ${roots//-u /-G } linked.o local.o
ld -m "$emulation" -r --gc-sections $roots -o "$out" local.o
