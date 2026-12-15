/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Hosted harness for the SAME freestanding core used by the native desktop. */
#define _POSIX_C_SOURCE 200809L
#include "guest.h"
#include "guest_memory.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <string.h>
static int input(void *opaque) { (void)opaque;unsigned char c;return read(0,&c,1)==1?c:-1; }
static const char prompt[]="linux-guest# ";
static size_t matched;
static int test_input(void *opaque) {
    (void)opaque;
    static const char *commands="uname -srm; busybox 2>&1 | head -n 1; printf mnOS | sha256sum; poweroff -f\n";
    return matched==sizeof prompt-1 && *commands ? (unsigned char)*commands++ : -1;
}
static void output(void *opaque,unsigned char c) {
    (void)opaque;
    fputc(c,stdout);
    if(matched<sizeof prompt-1)matched=c==prompt[matched]?matched+1:(c==prompt[0]);
}
static size_t load(struct guest *g,const char *path,uint64_t address,size_t limit) {
    FILE *f=fopen(path,"rb");if(!f){perror(path);exit(1);}
    unsigned char b[4096];size_t n,total=0;
    while((n=fread(b,1,sizeof b,f))) {
        if(n>limit-total||!guest_copy(g,address,b,n)){
            fprintf(stderr,"%s exceeds its guest boot region\n",path);exit(1);
        }
        address+=n;total+=n;
    }
    if(ferror(f)){perror(path);exit(1);}
    fclose(f);
    if(!total){fprintf(stderr,"%s is empty\n",path);exit(1);}
    return total;
}
int main(int argc,char **argv) {
    bool test=argc==4&&!strcmp(argv[3],"--boot-test");
    if(argc!=3&&!test){fprintf(stderr,"Usage: %s Image machine.dtb [--boot-test]\n",argv[0]);return 2;}
    /* The DTB stays below 64 MiB, but the framebuffer starts at 64 MiB.
     * Use the desktop's minimum RAM and patch the actual guest size into it. */
    const size_t ram_size=GUEST_MIN_RAM;
    struct guest g;unsigned char *ram=calloc(1,ram_size);if(!ram)return 1;
    guest_init(&g,ram,ram_size);g.input=test?test_input:input;g.output=output;
    load(&g,argv[1],GUEST_BASE+GUEST_LOAD,GUEST_DTB-GUEST_LOAD);
    size_t dtb_size=load(&g,argv[2],GUEST_BASE+GUEST_DTB,GUEST_DTB_SIZE);
    if(!guest_dtb_memory(ram+GUEST_DTB,dtb_size,ram_size)){
        fputs("Invalid guest device tree\n",stderr);free(ram);return 1;
    }
    setvbuf(stdout,NULL,_IONBF,0);
    if(!test){int old=fcntl(0,F_GETFL);if(old>=0)fcntl(0,F_SETFL,old|O_NONBLOCK);}
    for(unsigned i=0;i<300000&&!g.stopped;i++)guest_run(&g,100000);
    fprintf(stderr,"\nGUEST state=%u pc=%llx cause=%llx value=%llx instructions=%llu\n",g.stopped,(unsigned long long)g.pc,(unsigned long long)g.cause,(unsigned long long)g.tval,(unsigned long long)g.retired);
    free(ram);return g.stopped==1?0:1;
}
