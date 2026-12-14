/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Link the exact string object used in the kernel into a freestanding test.
 * The test runner supplies only the stack-guard ABI and a Linux exit trap. */
#include <stdint.h>
#include <stddef.h>
void *memcpy(void *,const void *,size_t);
void *memset(void *,int,size_t);
static _Alignas(4096) uint8_t source[8192],target[8192];
uint64_t __stack_chk_guard;
static _Noreturn void finish(int status) {
#if defined(__aarch64__)
    register long result __asm__("x0")=status;
    register long call __asm__("x8")=93;
    __asm__ volatile("svc #0"::"r"(call),"r"(result):"memory");
#elif defined(__x86_64__)
    __asm__ volatile("syscall"::"a"(60L),"D"((long)status):"rcx","r11","memory");
#else
#error unsupported memory test architecture
#endif
    __builtin_unreachable();
}
_Noreturn void __stack_chk_fail(void){finish(99);}
#if defined(__x86_64__)
__attribute__((force_align_arg_pointer))
#endif
_Noreturn void _start(void) {
    for(unsigned i=0;i<8192;i++)source[i]=(uint8_t)(17*i+67);
    for(unsigned i=0;i<8;i++)for(unsigned j=0;j<8;j++)for(unsigned k=0;k<160;k++) {
        unsigned n=k<128?k:4096-(k-128);
        uint8_t *d=target+16+i;
        uint8_t *s=source+16+j;
        d[-1]=0x36;d[n]=0x47;
        if(memcpy(d,s,n)!=d)finish(1);
        for(unsigned off=0;off<n;off++)if(d[off]!=s[off])finish(2);
        if(d[-1]!=0x36||d[n]!=0x47)finish(3);
        if(memset(d,-257,n)!=d)finish(4);
        for(unsigned off=0;off<n;off++)if(d[off]!=255)finish(5);
        if(d[-1]!=0x36||d[n]!=0x47)finish(6);
    }
    finish(0);
}
