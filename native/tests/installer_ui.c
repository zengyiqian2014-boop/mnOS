/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Exercise the actual installer renderer at its minimum size. Unreferenced
 * firmware entry points are removed by --gc-sections. No UEFI I/O occurs. */
#include <assert.h>
#include <stdio.h>
#include "../installer/main.c"

enum { SCREEN_W = 800, SCREEN_H = 600, PITCH = 821, BORDER = 16 };
static uint32_t screen[PITCH * SCREEN_H + 2 * BORDER];
static uint32_t incremental[PITCH * SCREEN_H];
static void check_progress(void) {
    /* Use the real cursor on top of the moving bar. The partial update must
     * match a full redraw even after switching between one and two digits. */
    stage = 2;
    percent = 0;
    mouse_visible = true;
    mouse_x = 390;
    mouse_y = 312;
    draw();
    const unsigned steps[] = {1, 9, 10, 47, 48, 49, 50, 51, 73, 98, 99};
    for (size_t i = 0; i < sizeof steps / sizeof steps[0]; ++i) {
        unsigned n = steps[i];
        assert(text_width(progress_label(n), 18) <= 640);
        progress(n);
        assert(percent == n);
        memcpy(incremental, pixels, sizeof incremental);
        draw();
        assert(!memcmp(incremental, pixels, sizeof incremental));
        unsigned edge = 20 + 760 * n / 100;
        assert(pixels[311 * pitch + edge - 1] == (format ? 0x86e8cb : 0xcbe886));
        assert(pixels[311 * pitch + edge] == rgb(0x2b4050));
    }
    progress(1);
    progress(100);
    assert(percent == 99);
    mouse_visible = false;
}
enum { BOOT_LBA = 4096, IMAGE_BYTES = 64 * 65536 + 17 };
static uint8_t image[IMAGE_BYTES];
static size_t seen, bad_at;
static unsigned last_number, messages;
static bool read_error;
bool storage_read(const struct target *disk, uint64_t lba, unsigned sectors, void *data) {
    assert(disk == targets);
    assert(lba == BOOT_LBA + seen / 512 && seen < IMAGE_BYTES);
    assert(data == bounce && (uintptr_t)data % 4096 == 0);
    size_t len = IMAGE_BYTES - seen;
    if (len > sizeof bounce) len = sizeof bounce;
    assert(sectors == (len + 511) / 512);
    if (read_error && seen <= bad_at && bad_at < seen + len)
        return false;
    memset(data, 0xa5, sectors * 512);
    memcpy(data, image + seen, len);
    if (seen <= bad_at && bad_at < seen + len)
        bounce[bad_at - seen] ^= 1;
    seen += len;
    return true;
}
static status record_line(void *out, const uint16_t *line) {
    assert(out == system->out && line[0] == 'I' && line[7] == ' ');
    unsigned n = 0;
    size_t i = 8;
    for (; line[i] >= '0' && line[i] <= '9'; i++)
        n = n * 10 + line[i] - '0';
    assert(line[i] == '%' && line[i + 3] && n > last_number && n <= 99);
    last_number = n;
    messages++;
    return 0;
}
static void check_readback(void) {
    struct console console = {.print = record_line};
    struct system_table table = {.out = &console};
    system = &table;
    pixels = NULL;
    assert(!verify_boot_files(targets, BOOT_LBA, image, 0));
    for (size_t i = 0; i < sizeof image; i++) image[i] = (uint8_t)(i * 17 + i / 65536);
    const size_t cases[] = {0, 65535, 65536, IMAGE_BYTES - 1, IMAGE_BYTES};
    for (unsigned mode = 0; mode < 2; mode++) {
        read_error = mode != 0;
        chinese = mode != 0;
        for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
            seen = last_number = messages = percent = 0;
            bad_at = cases[i];
            progress(1);
            for (unsigned n = 1; n <= 100; n++) boot_write_progress(n);
            assert(percent == 50);
            bool ok = verify_boot_files(targets, BOOT_LBA, image, sizeof image);
            assert(ok == (bad_at == IMAGE_BYTES));
            assert(messages <= 16);
            if (ok)
                assert(seen == IMAGE_BYTES && percent == 99 && last_number == 99);
            else
                assert(percent == 51 + (bad_at / 65536 * 65536) * 48 / IMAGE_BYTES);
        }
    }
    system = NULL;
}
static void verify_glyphs(void) {
    FILE *file = fopen("installer/main.c", "rb");
    char line[1024];
    assert(file);
    while (fgets(line, sizeof line, file)) {
        size_t p = 0, n = strlen(line);
        while (p < n) {
            uint32_t code = font_decode(line, n, &p);
            if (code < 32)
                continue;
            assert(code != 0xfffd);
            for (unsigned size = 18; size <= 28; size += 10) {
                const struct glyph *g = font_find(code, size);
                uint8_t out[4096];
                assert(g && g->code == code && g->size == size);
                assert(font_unpack(g, out, sizeof out));
            }
        }
    }
    assert(!ferror(file));
    fclose(file);
}
static void check_frame(void) {
    draw();
    for (unsigned i = 0; i < BORDER; i++) {
        assert(!screen[i]);
        assert(!pixels[pitch * height + i]);
    }
    for (unsigned y = 0; y < height; y++)
        for (unsigned x = width; x < pitch; x++)
            assert(!pixels[y * pitch + x]);
}
static void render(bool zh, bool arm64) {
    chinese = zh;
    storage.arm64 = arm64;
    storage.minimum = MN_DATA_START + MN_MIN_DATA_SECTORS;
    count = 16;
    for (unsigned i = 0; i < count; i++) {
        targets[i].location = arm64 ? UINT64_MAX : 2;
        targets[i].sectors = UINT64_MAX / 512;
        char line[100];
        disk_label(line, i);
        assert(text_width(line, 18) < 660);
    }
    stage = 0;
    for (chosen = 0; chosen < count; chosen++) {
        assert(first_row() <= chosen && chosen < first_row() + VISIBLE_ROWS);
        check_frame();
        unsigned row = chosen - first_row();
        unsigned at = (10 + ROW_TOP + row * ROW_STEP) * pitch + 20;
        assert(pixels[at] == 0x7fe3c6);
        assert(10 + ROW_TOP + row * ROW_STEP + ROW_HEIGHT < 10 + 402);
    }
    chosen = 15;
    first_boot = false;
    check_frame();
    stage = 1;
    too_long = false;
    check_frame();
    first_boot = true;
    check_frame();
    too_long = true;
    check_frame();
    check_progress();
    check_frame();
    stage = 3;
    message = tr("Boot files and storage verified.", "启动文件和文件系统已校验。");
    boot_recorded = true;
    check_frame();
    boot_recorded = false;
    check_frame();
    first_boot = false;
    check_frame();
    first_boot = true;
    stage = 0;
    count = chosen = 0;
    check_frame();
}
int main(void) {
    verify_glyphs();
    pixels = screen + BORDER;
    width = SCREEN_W;
    height = SCREEN_H;
    pitch = PITCH;
    format = 1;
    for (unsigned i = 0; i < 4; i++) {
        format = 1;
        render(i & 1, i & 2);
        format = 0;
        check_progress();
    }
    check_readback();
    puts("INSTALLER READBACK PASS partial redraw, serial progress, final sector, mismatch and I/O failure");
    puts("INSTALLER UI PASS 800x600, padded rows, both languages, IDE and MMIO, 16 selections and all installer glyphs");
}
