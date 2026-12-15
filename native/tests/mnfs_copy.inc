/* Included by mnfs.c: exercise the production copy transaction with its disk harness. */
static unsigned copy_allocations, copy_fail_allocation;
static void *copy_alloc(size_t size) {
    if (++copy_allocations == copy_fail_allocation) return NULL;
    return malloc(size);
}
static void copy_files(void) {
    struct disk d = {.data = calloc(1, BYTES)}; struct mnfs_io device = io(&d); struct mnfs f;
    assert(d.data); ok(mnfs_format(&f,&device)); ok(mnfs_create(&f,"/source",false));
    unsigned char block[MNFS_BLOCK], zero[64]={0};
    for(unsigned i=0;i<90;i++) {
        for(unsigned j=0;j<MNFS_BLOCK;j++)block[j]=(uint8_t)(i*19+j*43+(j>>8));
        ok(mnfs_write(&f,"/source",(uint64_t)i*2*MNFS_BLOCK,block,sizeof block));
    }
    ok(mnfs_truncate(&f,"/source",(uint64_t)69*2*MNFS_BLOCK+123));
    uint64_t high=(1ULL<<45)+37;
    ok(mnfs_write(&f,"/source",high,"far-end",7));
    unsigned flushes=d.flushes; uint64_t generation=f.generation; d.reads=0;
    ok(mnfs_copy(&f,"/source","/copy"));
    assert(d.flushes==flushes+2 && f.generation==generation+1 && d.reads<1000);
    struct mnfs_stat source,copy;
    ok(mnfs_stat(&f,"/source",&source));ok(mnfs_stat(&f,"/copy",&copy));
    assert(source.inode!=copy.inode && source.size==high+7 && copy.size==source.size);
    for(unsigned i=0;i<70;i++) {
        for(unsigned j=0;j<MNFS_BLOCK;j++)block[j]=(uint8_t)(i*19+j*43+(j>>8));
        expect(&f,"/copy",(uint64_t)i*2*MNFS_BLOCK,block,i==69?123:sizeof block);
    }
    expect(&f,"/copy",(uint64_t)69*2*MNFS_BLOCK+123,zero,sizeof zero);
    expect(&f,"/copy",(uint64_t)70*2*MNFS_BLOCK,zero,sizeof zero);
    expect(&f,"/copy",MNFS_BLOCK,zero,sizeof zero);expect(&f,"/copy",high,"far-end",7);
    for(unsigned j=0;j<MNFS_BLOCK;j++)block[j]=(uint8_t)(j*43+(j>>8));
    unsigned matches=0;uint64_t payloads[2]={0};
    for(unsigned n=2;n<BLOCKS;n++)if(!memcmp(d.data+(uint64_t)n*MNFS_BLOCK,block,sizeof block)) {
        assert(matches<2);payloads[matches++]=n;
    }
    assert(matches==2); /* Independent physical data, not just separate inode IDs. */
    d.data[payloads[1]*MNFS_BLOCK+200]^=1;
    size_t got;unsigned char check[MNFS_BLOCK];
    int a=mnfs_read(&f,"/source",0,check,sizeof check,&got);
    int b=mnfs_read(&f,"/copy",0,check,sizeof check,&got);
    assert((a==MN_OK&&b==MN_CORRUPT)||(a==MN_CORRUPT&&b==MN_OK));
    d.data[payloads[1]*MNFS_BLOCK+200]^=1;
    assert(mnfs_copy(&f,"/source","/copy")==MN_EXISTS);
    assert(mnfs_copy(&f,"/source","/source")==MN_EXISTS);
    assert(mnfs_copy(&f,"/","/directory-copy")==MN_ISDIR);
    assert(mnfs_copy(&f,"/source","/missing/child")==MN_NOENT);
    ok(mnfs_create(&f,"/empty",false));ok(mnfs_copy(&f,"/empty","/empty-copy"));
    ok(mnfs_truncate(&f,"/empty",(1ULL<<45)));ok(mnfs_copy(&f,"/empty","/hole-copy"));
    ok(mnfs_stat(&f,"/hole-copy",&copy));assert(copy.size==(1ULL<<45));
    expect(&f,"/hole-copy",(1ULL<<45)-64,zero,sizeof zero);
    ok(mnfs_snapshot(&f,0));ok(mnfs_remove(&f,"/source"));ok(mnfs_collect(&f));
    ok(mnfs_write(&f,"/copy",0,"changed",7));ok(mnfs_snapshot(&f,1));
    mnfs_close(&f);ok(mnfs_mount(&f,&device,false));
    expect(&f,"/source",0,block,sizeof block);expect(&f,"/copy",0,block,sizeof block);
    expect(&f,"/copy",high,"far-end",7);
    assert(mnfs_copy(&f,"/source","/readonly")==MN_RO);
    mnfs_close(&f);free(d.data);
    puts("PASS MNFS copy: 71 sparse extents above 32 TiB, tombstones, independent blocks, one checkpoint, snapshots and remount");
}
static void copy_failure(bool cached) {
    struct disk d={.data=calloc(1,BYTES),.stable=cached?calloc(1,BYTES):NULL};
    struct mnfs_io device=io(&d);struct mnfs f;unsigned char block[MNFS_BLOCK];
    assert(d.data);memset(block,0x79,sizeof block);ok(mnfs_format(&f,&device));
    ok(mnfs_create(&f,"/source",false));ok(mnfs_write(&f,"/source",0,block,sizeof block));
    uint64_t high=(1ULL<<45)+41;ok(mnfs_write(&f,"/source",high,"tail",4));mnfs_close(&f);
    unsigned char *baseline=malloc(BYTES);assert(baseline);memcpy(baseline,d.data,BYTES);
    ok(mnfs_mount(&f,&device,true));d.operations=0;ok(mnfs_copy(&f,"/source","/copy"));
    unsigned steps=d.operations;mnfs_close(&f);
    for(unsigned torn=0;torn<2;torn++)for(unsigned fail=1;fail<=steps;fail++) {
        memcpy(d.data,baseline,BYTES);if(cached)memcpy(d.stable,baseline,BYTES);
        memset(d.dirty,0,sizeof d.dirty);d.fail_at=0;ok(mnfs_mount(&f,&device,true));
        uint64_t root=f.root,next=f.next_inode;d.operations=0;d.fail_at=fail;d.torn=torn;
        assert(mnfs_copy(&f,"/source","/copy")==MN_IO);
        assert(f.root==root&&f.next_inode==next&&f.poisoned);
        struct mnfs_stat st;assert(mnfs_stat(&f,"/copy",&st)==MN_NOENT);mnfs_close(&f);
        if(cached){persist(&d,fail%2);memcpy(d.data,d.stable,BYTES);memset(d.dirty,0,sizeof d.dirty);}
        d.fail_at=0;ok(mnfs_mount(&f,&device,false));
        expect(&f,"/source",0,block,sizeof block);expect(&f,"/source",high,"tail",4);
        int e=mnfs_stat(&f,"/copy",&st);assert(e==MN_NOENT||e==MN_OK);
        if(!e){assert(st.size==high+4);expect(&f,"/copy",0,block,sizeof block);expect(&f,"/copy",high,"tail",4);}
        mnfs_close(&f);
    }
    /* Every allocation boundary rolls back before commit and permits a retry. */
    device.allocate=copy_alloc;memcpy(d.data,baseline,BYTES);d.fail_at=0;
    ok(mnfs_mount(&f,&device,true));copy_allocations=0;ok(mnfs_copy(&f,"/source","/copy"));
    unsigned allocations=copy_allocations;mnfs_close(&f);
    for(unsigned fail=1;fail<=allocations;fail++) {
        memcpy(d.data,baseline,BYTES);copy_fail_allocation=0;ok(mnfs_mount(&f,&device,true));
        uint64_t root=f.root,next=f.next_inode;copy_allocations=0;copy_fail_allocation=fail;
        assert(mnfs_copy(&f,"/source","/copy")==MN_NOMEM);copy_fail_allocation=0;
        assert(f.root==root&&f.next_inode==next&&!f.poisoned);
        struct mnfs_stat st;assert(mnfs_stat(&f,"/copy",&st)==MN_NOENT);
        ok(mnfs_copy(&f,"/source","/copy"));expect(&f,"/copy",high,"tail",4);mnfs_close(&f);
    }
    free(baseline);free(d.data);free(d.stable);
    printf("PASS MNFS copy: %u write/flush failures and %u allocation failures, torn writes, cache=%s\n",steps*2,allocations,cached?"reordered":"write-through");
}
static void copy_rejection(void) {
    struct disk d={.data=calloc(1,BYTES)};struct mnfs_io device=io(&d);struct mnfs f;
    assert(d.data);ok(mnfs_format(&f,&device));ok(mnfs_create(&f,"/source",false));
    unsigned char bytes[MNFS_BLOCK];memset(bytes,0x47,sizeof bytes);
    ok(mnfs_write(&f,"/source",0,bytes,sizeof bytes));
    uint64_t high=(1ULL<<45)+1;ok(mnfs_write(&f,"/source",high,"bad-tail",8));
    uint64_t damaged=0;
    for(unsigned n=2;n<BLOCKS;n++)if(!memcmp(d.data+(uint64_t)n*MNFS_BLOCK+1,"bad-tail",8)) {assert(!damaged);damaged=n;}
    assert(damaged);d.data[damaged*MNFS_BLOCK+30]^=1;
    uint64_t root=f.root,next=f.next_inode;unsigned operations=d.operations;
    assert(mnfs_copy(&f,"/source","/copy")==MN_CORRUPT);
    assert(d.operations>operations&&f.root==root&&f.next_inode==next&&!f.poisoned);
    struct mnfs_stat st;assert(mnfs_stat(&f,"/copy",&st)==MN_NOENT);
    d.data[damaged*MNFS_BLOCK+30]^=1;ok(mnfs_collect(&f));
    ok(mnfs_copy(&f,"/source","/copy"));expect(&f,"/copy",high,"bad-tail",8);
    mnfs_close(&f);free(d.data);
    d=(struct disk){.data=calloc(1,BYTES)};device=io(&d);device.blocks=96;
    ok(mnfs_format(&f,&device));ok(mnfs_create(&f,"/source",false));
    unsigned char *payload=malloc(32u*MNFS_BLOCK);assert(payload);
    for(unsigned n=0;n<32u*MNFS_BLOCK;n++)payload[n]=(uint8_t)(n*61+(n>>8));
    ok(mnfs_write(&f,"/source",0,payload,32u*MNFS_BLOCK));
    root=f.root;next=f.next_inode;
    assert(mnfs_copy(&f,"/source","/copy")==MN_NOSPC);
    assert(f.root==root&&f.next_inode==next&&!f.poisoned);
    assert(mnfs_stat(&f,"/copy",&st)==MN_NOENT);ok(mnfs_collect(&f));
    mnfs_close(&f);ok(mnfs_mount(&f,&device,false));
    assert(mnfs_stat(&f,"/copy",&st)==MN_NOENT);expect(&f,"/source",0,payload,32u*MNFS_BLOCK);
    mnfs_close(&f);free(payload);free(d.data);
    puts("PASS MNFS copy: late source corruption and mid-copy ENOSPC publish no partial destination; source and inode state preserved");
}
