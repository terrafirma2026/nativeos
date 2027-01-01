#!/bin/bash
# Build one NRD1 source and exercise its identify/attach callbacks in two bare VMs.
cd "$(dirname "$0")/../.." || exit 1
set -eu
out=$(mktemp -d /tmp/usb-module-XXXXXX)
trap 'rm -rf -- "$out"' EXIT
cat > "$out/example.c" <<'EOF'
#include "driver.h"
static unsigned calls=7;
int main(void){
    driver_bind(ND_USB,"Composite");
    driver_match(0x1234,0x5678);
    driver_state[0]=++calls;
    if(driver_usb_interface(2))return !driver_usb_queue(129,0,64,1);
    return 0;
}
EOF
for pair in i686:nx32 aarch64:nxaa x86_64:nx64;do
  bash drivers/modules/build-usb.sh "${pair%:*}" "$out/example.c" "$out/test.${pair#*:}"
  echo "built $pair"
done
cat > "$out/probe.c" <<'EOF'
#include "drivers/modules/format.h"
#include "dev/tiny/include/driver.h"
extern unsigned char package[],end[];
static unsigned char buffer[3*NX_MAX] __attribute__((aligned(65536)));
#ifdef __aarch64__
void *memset(void *x,int value,__SIZE_TYPE__ n){unsigned char *p=x; while(n--)*p++=value;return x;}
#endif
void exercise(void){
    unsigned entry;
    int ok=driver_image(package,end-package,&entry)&&nx_unpack(buffer,package+8,end-package-8,entry);
    if(ok){
        volatile NativeDriver *mail=(void *)(buffer+NX_MAX+NX_MAIL_OFFSET);
        volatile NativeUsb *io=(void *)((volatile NativePci *)(mail+1)+1);
        int (*call)(void)=(void *)(buffer+entry);
        ok=!call()&&mail->profile==ND_USB&&mail->value==0x56781234&&mail->state[0]==8;
        mail->event=ND_ATTACH;io->mask=1u<<3;
        ((unsigned *)(buffer+NX_MAX*2))[1024]=4;
        ok=ok&&!call()&&mail->state[0]==9&&io->count==1&&io->queue[0].address==129;
    }
#ifdef __aarch64__
    *(volatile unsigned *)0x9000000=ok?'Y':'N';
#else
    __asm__ volatile("outb %0,$0xe9"::"a"((unsigned char)(ok?'Y':'N')));
#endif
    for(;;){}
}
EOF
for arch in i686 aarch64;do
 if [ "$arch" = i686 ];then
    ext=nx32; addr=0x100000; flags=(-mno-sse -mno-sse2); cmd=(qemu-system-i386 -debugcon stdio -serial none)
    printf '.section .boot,"ax"\n.long 0x1badb002,0,-0x1badb002\n.globl _start\n_start: mov $0x800000,%%esp; call exercise\n' > "$out/start.S"
 else
    ext=nxaa; addr=0x40100000; flags=(-mgeneral-regs-only); cmd=(qemu-system-aarch64 -machine virt -cpu cortex-a72 -serial stdio)
    printf '.section .boot,"ax"\n.globl _start\n_start: ldr x0,=0x41000000; mov sp,x0; bl exercise\n' > "$out/start.S"
 fi
 printf '.section .image,"a"\n.globl package,end\npackage: .incbin "%s/test.%s"\nend:\n' "$out" "$ext" >> "$out/start.S"
 echo "ENTRY(_start) SECTIONS { . = $addr; .text : { *(.boot) *(.text*) *(.rodata*) *(.image) } .bss : { *(.bss*) } }" > "$out/test.ld"
 clang --target="$arch-none-elf" "${flags[@]}" -ffreestanding -DNATIVE_USB_MODULES -Os -fno-pie -fno-stack-protector -I. -c "$out/start.S" -o "$out/s.o"
 clang --target="$arch-none-elf" "${flags[@]}" -ffreestanding -DNATIVE_USB_MODULES -Os -fno-pie -fno-stack-protector -I. -c "$out/probe.c" -o "$out/p.o"
 clang --target="$arch-none-elf" "${flags[@]}" -ffreestanding -Os -fno-pie -fno-stack-protector -I. -c core/runtime.c -o "$out/r.o"
 ld.lld -T "$out/test.ld" -o "$out/check.elf" "$out/s.o" "$out/p.o" "$out/r.o"
 timeout -k 1 2 "${cmd[@]}" -display none -no-reboot -monitor none -kernel "$out/check.elf" >"$out/run.$ext" || test "$?" = 124
 grep -qx Y "$out/run.$ext" || { cat "$out/run.$ext";exit 1; }
 echo "PASS $arch USB callback execution"
done