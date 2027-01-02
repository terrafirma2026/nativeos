#pragma once
#ifdef USB_ARM_TEST
// Run this same register model with the freestanding ARM64 runtime.
__asm__(".section .text.start,\"ax\"\n.global _start\n_start:\n"
        "mov x0,#0x44000000\nmov sp,x0\nbl main\nb test_exit\n.previous");
static void semihost(unsigned op,const void *arg){
    register uintptr_t x0 __asm__("x0")=op,x1 __asm__("x1")=(uintptr_t)arg;
    __asm__ volatile("hlt #0xf000":"+r"(x0),"+r"(x1)::"memory");
}
__attribute__((noreturn)) void test_exit(unsigned code){
    uintptr_t result[]={0x20026,code};
    semihost(0x20,result);__builtin_trap();
}
#undef assert
#define assert(c) do{if(!(c)){semihost(4,"FAIL " #c "\n");test_exit(1);}}while(0)
#define puts(s) semihost(4,s "\n")
#endif
