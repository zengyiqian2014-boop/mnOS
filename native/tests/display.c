/* SPDX-License-Identifier: GPL-3.0-or-later
 * Test the kernel's native renderer without a real framebuffer or firmware.
 * Only the drawing primitives under test are linked into this hosted binary.
 */
#include "../src/ui.c"
#include <assert.h>
#include <limits.h>
#include <stdio.h>

struct boot_info boot;

static void compare_wallpaper(int w, int h, unsigned mode) {
    width = w;
    height = h;
    wallpaper = mode;
    size_t area = (size_t)w * h;
    const size_t max = sizeof canvas / sizeof *canvas;
    assert(area <= max);
    for (size_t i = 0; i < area; i++)
        canvas[i] = 0xfedcba98;
    if (area < max)
        canvas[area] = 0xc001beef;
    fill_wallpaper();
    /* Scalar definition of the gradient. In particular, the panel must
     * be completely overwritten even when no session is signed in. */
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            unsigned d = (unsigned)((int64_t)(w - x) * (h - y) * 54 / ((int64_t)w * h));
            uint32_t expected =
                mode == 2 ? BG : ((12 + d / 5) << 16) | ((25 + d / 2) << 8) | (38 + d);
            assert(canvas[(size_t)y * w + x] == expected);
        }
    if (area < max)
        assert(canvas[area] == 0xc001beef);
}

enum { W = 83, H = 45, Stride = 97, Guard = 9 };
static uint32_t output[2 * Guard + Stride * H];
static const uint32_t untouched = 0xa88a8aa8;
static uint32_t physical_rgb(uint32_t color) {
    return (((color >> 16) & 255u) << boot.fb.red) | (((color >> 8) & 255u) << boot.fb.green) |
           ((color & 255u) << boot.fb.blue);
}
static void reset_output(void) {
    for (size_t i = 0; i < sizeof output / sizeof *output; i++)
        output[i] = untouched;
}
static void check_guards(void) {
    for (unsigned i = 0; i < Guard; i++) {
        assert(output[i] == untouched);
        assert(output[Guard + Stride * H + i] == untouched);
    }
    for (unsigned y = 0; y < H; y++)
        for (unsigned x = W; x < Stride; x++)
            assert(output[Guard + y * Stride + x] == untouched);
}
static void check_rect(int x, int y, int w, int h) {
    reset_output();
    display_rect(x, y, w, h);
    check_guards();
    for (int j = 0; j < H; j++)
        for (int i = 0; i < W; i++) {
            bool inside = i >= x && j >= y && i < (int64_t)x + w && j < (int64_t)y + h;
            assert(output[Guard + j * Stride + i] ==
                   (inside ? physical_rgb(canvas[j * W + i]) : untouched));
        }
}
static void check_cursor(int x, int y) {
    reset_output();
    cursor_x = x;
    cursor_y = y;
    cursor_dirty = true;
    cursor();
    assert(old_x == x && old_y == y && !cursor_dirty);
    check_guards();
    for (int j = 0; j < H; j++)
        for (int i = 0; i < W; i++) {
            int dx = i - x, dy = j - y;
            if (dx < 0 || dx >= 20 || dy < 0 || dy >= 27) {
                assert(output[Guard + j * Stride + i] == untouched);
                continue;
            }
            unsigned d = coverage[dy][dx].dark, l = coverage[dy][dx].light;
            assert(d + l <= 16);
            uint32_t v = 0;
            for (unsigned bit = 0; bit < 24; bit += 8) {
                unsigned c = ((canvas[j * W + i] >> bit) & 255) * (16 - d - l);
                c += ((0x101d28u >> bit) & 255) * d + ((0xe9f3f5u >> bit) & 255) * l;
                v |= (c / 16) << bit;
            }
            assert(output[Guard + j * Stride + i] == physical_rgb(v));
        }
}
static void check_framebuffer(unsigned r, unsigned g, unsigned b) {
    width = W;
    height = H;
    boot.fb = (struct framebuffer){output + Guard, W, H, Stride * sizeof(uint32_t), r, g, b};
    for (int i = 0; i < W * H; i++)
        canvas[i] = (uint32_t)i * 0x71dd4a27u;
    check_rect(0, 0, W, H);
    check_rect(-5, -6, 19, 14);
    check_rect(W - 4, H - 1, INT_MAX, INT_MAX);
    check_rect(0, 0, 0, H);
    check_rect(0, 0, W, -1);
    check_rect(INT_MIN, INT_MIN, 1, 2);
    check_rect(INT_MAX, INT_MAX, 10, 10);
    check_cursor(10, 8);
    check_cursor(W - 2, H - 5);
    for (int i = 0; i < W * H; i++)
        canvas[i] ^= 0xffffffu;
    check_cursor(10, 8);
}
static void check_refresh(void) {
    painted_minutes = 0;
    windows[0].open = true;
    page = 0;
    unsigned count = 0;
    for (unsigned t = 1; t <= 60 * PIT_HZ; t++) {
        assert(!periodic_redraw(t / PIT_HZ, t, true));
        count += periodic_redraw(t / PIT_HZ, t, false);
    }
    assert(count == 1);
    painted_minutes = 1;
    for (int i = 3; i < APP_COUNT; i++) {
        windows[i].open = true;
        assert(periodic_redraw(61, 61 * PIT_HZ, false));
        assert(!periodic_redraw(61, 61 * PIT_HZ, true));
        windows[i].minimized = true;
        assert(!periodic_redraw(61, 61 * PIT_HZ, false));
    }
    page = 7;
    windows[7].minimized = false;
    assert(periodic_redraw(61, 61 * PIT_HZ + 10, false));
    assert(!periodic_redraw(61, 61 * PIT_HZ + 10, true));
    assert(!periodic_redraw(61, 61 * PIT_HZ + 11, false));
}
int main(void) {
    for (unsigned i = 0; i < ARRAY_SIZE(modes); i++)
        for (unsigned mode = 0; mode < 3; mode++)
            compare_wallpaper(modes[i][0], modes[i][1], mode);
    compare_wallpaper(800, 600, 0);
    compare_wallpaper(1366, 768, 1);
    compare_wallpaper(1021, 761, 0);
    compare_wallpaper(1, 1, 0);
    compare_wallpaper(0, 0, 0);
    prepare_cursor();
    unsigned light = 0, dark = 0;
    for (unsigned i = 0; i < 27; i++)
        for (unsigned j = 0; j < 20; j++) {
            light += coverage[i][j].light;
            dark += coverage[i][j].dark;
        }
    assert(light && dark);
    check_framebuffer(16, 8, 0);
    check_framebuffer(0, 8, 16);
    check_framebuffer(8, 16, 0);
    check_framebuffer(24, 16, 8);
    check_refresh();
    puts("NATIVE DISPLAY PASS full canvas, gradient parity, pixel formats, clipping, cursor, pitch "
         "and idle redraw policy");
    return 0;
}
