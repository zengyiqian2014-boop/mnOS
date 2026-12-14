/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Exercise the actual installer renderer at its minimum size. Unreferenced
 * firmware entry points are removed by --gc-sections. No UEFI I/O occurs. */
#include <assert.h>
#include <stdio.h>
#include "../installer/main.c"

enum { SCREEN_W = 800, SCREEN_H = 600, PITCH = 821, BORDER = 16 };
static uint32_t screen[PITCH * SCREEN_H + 2 * BORDER];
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
    stage = 2;
    percent = 100;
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
    for (unsigned i = 0; i < 4; i++)
        render(i & 1, i & 2);
    puts("INSTALLER UI PASS 800x600, padded rows, both languages, IDE and MMIO, 16 selections and all installer glyphs");
}
