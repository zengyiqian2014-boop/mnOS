/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "efi_reclaim.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct memory_descriptor map[8];
static bool usable(uint64_t start, uint64_t bytes) {
    return efi_reclaimable(map, sizeof map, sizeof map[0], start, bytes);
}
int main(void) {
    const uint64_t base = 32ULL << 20, page = 4096;
    for (unsigned type = 0; type < 16; ++type) {
        memset(map, 0, sizeof map);
        map[0] = (struct memory_descriptor){.type=type,.physical=base,.pages=4};
        assert(usable(base,4*page) == (type==1||type==2||type==3||type==4||type==7));
        map[0].attributes = 1ULL << 63;
        assert(!usable(base,page));
    }
    memset(map,0,sizeof map);
    map[0]=(struct memory_descriptor){.type=2,.physical=base+page,.pages=2};
    map[1]=(struct memory_descriptor){.type=7,.physical=base,.pages=1};
    map[2]=(struct memory_descriptor){.type=4,.physical=base+3*page,.pages=1};
    assert(usable(base,4*page)); /* Unsorted, contiguous firmware map. */
    map[2].physical+=page;assert(!usable(base,4*page)); /* Hole. */
    map[2].physical=base+2*page;assert(!usable(base,3*page)); /* Inner overlap. */
    map[2].physical=base+3*page;map[2].type=9;assert(!usable(base,4*page));
    assert(usable(base,3*page)); /* ACPI outside the target remains untouched. */
    map[2].type=7;map[2].physical++;assert(!usable(base,4*page));
    map[2].physical=base+3*page;map[2].pages=UINT64_MAX;assert(!usable(base,page));
    assert(!usable(UINT64_MAX-1,4));assert(!usable(base,0));
    assert(!efi_reclaimable(NULL,sizeof map,sizeof map[0],base,page));
    assert(!efi_reclaimable(map,sizeof map-1,sizeof map[0],base,page));
    assert(!efi_reclaimable(map,sizeof map,1,base,page));
    struct { struct memory_descriptor descriptor; uint64_t extension; } extended[2]={
        {{.type=7,.physical=base,.pages=1},0},{{.type=3,.physical=base+page,.pages=1},0}};
    assert(efi_reclaimable(extended,sizeof extended,sizeof extended[0],base,2*page));
    puts("EFI RECLAIM PASS: disposable RAM only, runtime/ACPI/MMIO refusal, holes/overlap/alignment/overflow and extended descriptors");
}
