/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "guest_memory.h"
#include "guest.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t *pages[100], *unaligned_leaf;
static unsigned allocated;
static bool skew_leaf;
static uint64_t allocate(void){
    for(unsigned i=0;i<100;++i)if(!pages[i]){
        bool skew=skew_leaf&&allocated==3;
        uint8_t *p=malloc(skew?4098:4096);assert(p);
        if(skew){p[0]=0x17;p[4097]=0x53;unaligned_leaf=++p;}
        pages[i]=p;memset(p,0xa5,4096);++allocated;
        return (uint64_t)(i+1)*4096;
    }
    return 0;
}
static void *pointer(uint64_t p){assert(p&&p/4096<=100&&!(p&4095)&&pages[p/4096-1]);return pages[p/4096-1];}
static void release(uint64_t p){
    uint8_t *b=pointer(p);
    for(unsigned i=0;i<4096;++i)assert(!b[i]);
    if(b==unaligned_leaf){
        assert(b[-1]==0x17&&b[4096]==0x53);
        --b;unaligned_leaf=NULL;
    }
    free(b);pages[p/4096-1]=NULL;--allocated;
}
extern const unsigned char linux_dtb_start[],linux_dtb_end[];
int main(void){
    struct guest_memory m={.bytes=UINT64_C(1)<<39,.budget=100,.allocate=allocate,.pointer=pointer,.release=release};
    const uint64_t addresses[]={0,4096,UINT64_C(1)<<21,UINT64_C(1)<<30,(UINT64_C(1)<<38)+4096,(UINT64_C(1)<<39)-4096};
    for(unsigned i=0;i<6;++i){uint8_t *b=guest_memory_page(&m,addresses[i]);assert(b);for(unsigned n=0;n<4096;++n)assert(!b[n]);b[0]=(uint8_t)(i+1);}
    assert(allocated<30);for(unsigned i=0;i<6;++i)assert(*(uint8_t *)guest_memory_page(&m,addresses[i])==i+1);
    assert(!guest_memory_page(&m,UINT64_C(1)<<39));
    struct guest vm;guest_init(&vm,NULL,(size_t)m.bytes);vm.ram_page=guest_memory_page;vm.ram_context=&m;
    assert(vm.x[11]==GUEST_BASE+GUEST_DTB);
    uint8_t payload[100];for(unsigned i=0;i<100;++i)payload[i]=(uint8_t)i;
    assert(guest_copy(&vm,GUEST_BASE+4090,payload,sizeof payload));
    assert(!memcmp((uint8_t *)guest_memory_page(&m,0)+4090,payload,6));
    assert(!memcmp(guest_memory_page(&m,4096),payload+6,94));
    assert(!guest_copy(&vm,GUEST_BASE+m.bytes-1,payload,sizeof payload));
    for(unsigned i=0;i<6;++i)memset(guest_memory_page(&m,addresses[i]),0x98+i,4096);
    guest_memory_clear(&m);assert(!allocated&&!m.pages&&!m.root);
    skew_leaf=true;
    uint8_t *leaf=guest_memory_page(&m,0);assert(leaf&&leaf==unaligned_leaf);
    memset(leaf,0x83,4096);
    guest_memory_clear(&m);assert(!allocated&&!unaligned_leaf&&!m.root);
    skew_leaf=false;
    m.budget=3;assert(!guest_memory_page(&m,0)&&m.failed);guest_memory_clear(&m);assert(!allocated&&!m.failed);
    uint8_t tree[512],copy[512];size_t size=(size_t)(linux_dtb_end-linux_dtb_start);assert(size<sizeof tree);
    memcpy(tree,linux_dtb_start,size);memcpy(copy,tree,size);
    assert(!guest_dtb_memory(tree,size,GUEST_BOOT_WINDOW));
    assert(!guest_dtb_memory(tree,size,GUEST_MIN_RAM-4096));
    assert(!memcmp(copy,tree,size));
    assert(guest_dtb_memory(tree,size,GUEST_MIN_RAM));
    assert(guest_dtb_memory(tree,size,UINT64_C(4)<<30));
    memcpy(copy,tree,size);assert(!guest_dtb_memory(tree,size-1,UINT64_C(4)<<30));assert(!memcmp(copy,tree,size));
    assert(!guest_dtb_memory(tree,size,1));assert(!guest_dtb_memory(tree,size,(UINT64_C(1)<<39)+4096));
    tree[8]=255;memcpy(copy,tree,size);assert(!guest_dtb_memory(tree,size,UINT64_C(1)<<30));assert(!memcmp(copy,tree,size));
    puts("PASS sparse guest pages: independent high addresses, zero fill, cross-page copies, bounds, allocation failure, wipe/free, DTB resizing and malformed-input rejection");
}
