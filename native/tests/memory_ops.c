/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

void *native_memcpy(void *,const void *,size_t);
void *native_memset(void *,int,size_t);

static uint8_t *guarded(size_t page) {
    uint8_t *p=mmap(NULL,3*page,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    assert(p!=MAP_FAILED);
    assert(mprotect(p+page,page,PROT_READ|PROT_WRITE)==0);
    return p+page;
}

static void compare(uint8_t *dst,const uint8_t *src,uint8_t *ref,size_t page,
                    size_t off,size_t from,size_t n) {
    assert(from+n<=page && off+n<=page);
    memset(ref,0xa5,page);
    memset(dst,0xa5,page);
    memcpy(ref+off,src+from,n);
    assert(native_memcpy(dst+off,src+from,n)==dst+off);
    assert(!memcmp(ref,dst,page));
    const int values[]={0,0x1ff,-258,0x107};
    for(unsigned i=0;i<sizeof values/sizeof *values;i++){
        memset(ref+off,values[i],n);
        assert(native_memset(dst+off,values[i],n)==dst+off);
        assert(!memcmp(ref,dst,page));
    }
}

int main(void) {
    long bytes=sysconf(_SC_PAGESIZE);
    assert(bytes>=4096);
    size_t page=(size_t)bytes;
    uint8_t *src=guarded(page),*dst=guarded(page),*ref=malloc(page);
    assert(ref);
    for(size_t i=0;i<page;i++)src[i]=(uint8_t)(i*173u+11u);
    assert(mprotect(src,page,PROT_READ)==0);
    for(size_t n=0;n<=136;n++) {
        for(unsigned d=0;d<8;d++)for(unsigned s=0;s<8;s++)
            compare(dst,src,ref,page,d,s,n);
        compare(dst,src,ref,page,0,page-n,n);
        compare(dst,src,ref,page,page-n,0,n);
        compare(dst,src,ref,page,page-n,page-n,n);
    }
    for(unsigned tail=0;tail<64;tail++){
        compare(dst,src,ref,page,0,tail,page-tail);
        compare(dst,src,ref,page,tail,0,page-tail);
        compare(dst,src,ref,page,tail,tail,page-tail);
    }
    free(ref);
    assert(!munmap(src-page,page*3));
    assert(!munmap(dst-page,page*3));
    puts("NATIVE MEMORY PASS copy/fill, 64 alignment pairs, full pages, inaccessible edges and read-only source");
    return 0;
}
