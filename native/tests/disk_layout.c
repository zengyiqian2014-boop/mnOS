/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "disk_layout.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define SECTORS (256u * 2048)
static uint8_t *disk;
static unsigned writes;
static bool fail_write;
static unsigned flushed, fail_flush, progress_value;
static void track(unsigned n) {
    assert(n > progress_value && n <= 100);
    if (n == 100)
        assert(flushed == 2 && !fail_flush);
    progress_value = n;
}
static bool read_disk(void *c, uint64_t lba, unsigned n, void *p) {
    (void)c;
    if (lba >= SECTORS || n > SECTORS - lba)
        return false;
    memcpy(p, disk + lba * 512, n * 512);
    return true;
}
static bool write_disk(void *c, uint64_t lba, unsigned n, const void *p) {
    (void)c;
    assert(n && n <= 128);
    if (fail_write || lba >= SECTORS || n > SECTORS - lba)
        return false;
    memcpy(disk + lba * 512, p, n * 512);
    writes++;
    return true;
}
static bool flush(void *c) {
    (void)c;
    return ++flushed != fail_flush;
}
static uint32_t u32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}
int main(void) {
    disk = calloc(SECTORS, 512);
    assert(disk);
    struct disk_io io = {NULL, SECTORS, read_disk, write_disk, flush};
    uint8_t guid[16] = {1, 2, 3, 4};
    uint8_t payload[1031];
    for (unsigned i = 0; i < sizeof payload; i++)
        payload[i] = (uint8_t)i;
    uint64_t start, len;
    assert(!disk_data_partition(&io, &start, &len));
    assert(!writes);
    assert(disk_install_boot(&io, payload, sizeof payload, false, guid, NULL));
    assert(disk_data_partition(&io, &start, &len));
    assert(start == MN_DATA_START && len == SECTORS - 33 - start);
    struct disk_boot_plan small;
    uint8_t partition[16], expected[16];
    memcpy(expected, guid, 16);
    expected[15] ^= 1;
    assert(disk_plan_boot(sizeof payload, &small));
    assert(disk_read_installed_esp(&io, &small, guid, partition));
    assert(!memcmp(expected, partition, 16));
    /* Read back the exact GPT partition type, unique ID, start, and end. */
    const unsigned offsets[] = {0, 16, 32, 40};
    for (unsigned i = 0; i < sizeof offsets / sizeof *offsets; i++) {
        uint8_t *field = disk + 2 * 512 + offsets[i];
        *field ^= 1;
        assert(!disk_read_installed_esp(&io, &small, guid, partition));
        *field ^= 1;
    }
    uint8_t *esp = disk + MN_ESP_START * 512;
    assert(!memcmp(esp + 82, "FAT32   ", 8) && esp[510] == 0x55 && esp[511] == 0xaa);
    uint8_t *fat = esp + 32 * 512;
    assert(u32(fat + 5 * 4) == 6 && u32(fat + 6 * 4) == 7 && u32(fat + 7 * 4) == 0x0fffffff);
    assert(!memcmp(fat, fat + 1024 * 512, 1024 * 512));
    uint8_t *data = esp + (32 + 2048) * 512;
    assert(!memcmp(data + 2 * 512 + 64, "BOOTX64 EFI", 11));
    assert(!memcmp(data + 3 * 512, payload, sizeof payload));
    assert(disk[510] == 0x55 && disk[511] == 0xaa && disk[450] == 0xee);
    assert(!memcmp(disk + (SECTORS - 1) * 512, "EFI PART", 8));
    disk[512 + 24] ^= 1;
    assert(!disk_data_partition(&io, &start, &len));
    disk[512 + 24] ^= 1;
    disk[2 * 512 + 128 + 40] ^= 1;
    assert(!disk_data_partition(&io, &start, &len));
    disk[2 * 512 + 128 + 40] ^= 1;
    unsigned before = writes;
    io.sectors = MN_DATA_START;
    assert(!disk_install_boot(&io, payload, sizeof payload, false, guid, NULL) && before == writes);
    io.sectors = SECTORS;
    fail_write = true;
    assert(!disk_install_boot(&io, payload, sizeof payload, false, guid, track));
    assert(!progress_value);
    fail_write = false;
    for (fail_flush = 1; fail_flush <= 2; ++fail_flush) {
        flushed = progress_value = 0;
        assert(!disk_install_boot(&io, payload, sizeof payload, false, guid, track));
        assert(flushed == fail_flush && progress_value < 100);
    }
    fail_flush = 0;
    /* Exercise unaligned inputs around sector and 64 KiB transfer boundaries.
     * Any padding must be zero and the next sector must be untouched. */
    const size_t sizes[] = {1, 511, 512, 513, 65535, 65536, 65537, 66048};
    uint8_t sample[66048 + 1];
    for (size_t j = 0; j < sizeof sample; ++j)
        sample[j] = (uint8_t)(j * 13 + 7);
    for (size_t j = 0; j < sizeof sizes / sizeof sizes[0]; ++j) {
        size_t size = sizes[j], rounded = (size + 511) & ~(size_t)511;
        uint8_t *dest = disk + small.payload_start * 512;
        memset(dest, 0xcd, rounded + 512);
        flushed = progress_value = 0;
        assert(disk_install_boot(&io, sample + 1, size, false, guid, track));
        assert(progress_value == 100 && !memcmp(dest, sample + 1, size));
        for (size_t k = size; k < rounded; ++k) assert(!dest[k]);
        for (size_t k = rounded; k < rounded + 512; ++k) assert(dest[k] == 0xcd);
    }
    assert(disk_install_boot(&io, payload, sizeof payload, true, guid, NULL));
    assert(!memcmp(data + 2 * 512 + 64, "BOOTAA64EFI", 11));
    /* A bundled distribution exceeds the old 32 MiB limit. Verify the actual
     * FAT chain, data partition and every payload byte after ESP growth. */
    size_t large_size=80u*1024u*1024u+31;uint8_t *large=malloc(large_size);assert(large);
    for(size_t i=0;i<large_size;i++)large[i]=(uint8_t)(i*37+(i>>20));
    struct disk_boot_plan plan;assert(disk_plan_boot(large_size,&plan));
    assert(plan.esp_sectors==256u*1024u&&plan.fat_sectors==2048);
    flushed = progress_value = 0;
    assert(disk_install_boot(&io,large,large_size,false,guid,track));
    assert(progress_value == 100);
    assert(!disk_read_installed_esp(&io, &small, guid, partition));
    assert(disk_read_installed_esp(&io, &plan, guid, partition));
    assert(!memcmp(expected, partition, 16));
    assert(disk_data_partition(&io,&start,&len)&&start==plan.data_start);
    assert(!memcmp(disk+plan.payload_start*512,large,large_size));
    assert(u32(esp+32)==plan.esp_sectors&&u32(esp+36)==plan.fat_sectors);
    assert(!memcmp(fat,fat+plan.fat_sectors*512,plan.fat_sectors*512));
    unsigned last=(unsigned)((large_size+511)/512)+4;
    assert(u32(fat+last*4)==0x0fffffff&&u32(fat+(last-1)*4)==last);
    before=writes;io.sectors=plan.data_start+32767;
    assert(!disk_install_boot(&io,large,large_size,false,guid,NULL)&&writes==before);
    assert(!disk_plan_boot(0,&plan)&&!disk_plan_boot((size_t)(1u<<30)+1,&plan));free(large);
    free(disk);
    puts("disk layout: GPT CRC/bounds, duplicate FATs, payload, architecture path and write "
         "failure passed");
    puts("INSTALLER WRITE PASS sector tails, 64 KiB batches, progress and both flush failures");
}
