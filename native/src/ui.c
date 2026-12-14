/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "auth.h"
#include "kernel.h"
#include "mnfs.h"
#include "process.h"
#include "font.h"
#include "history.h"
#include "icons.h"
#include "commands.h"
#include "linux_guest.h"
#include "usb.h"
#include "usb_platform.h"
#include "../vendor/qrcodegen/qrcodegen.h"
#define APP_COUNT 8
static void focus_app(int);
static uint32_t canvas[2560 * 1440] __attribute__((aligned(4096)));
static int width, height, page = -1, cursor_x = 640, cursor_y = 360, old_x = 640, old_y = 360;
static bool ready, dirty = true, cursor_dirty, left_down, power_dialog;
static bool clock_started;
static uint64_t clock_origin_ms, elapsed_ms, painted_minutes;
static uint64_t uptime_seconds(void) {
    const uint64_t current=usb_millis();
    // Interrupt counts may lag during interpreter work and then catch up in
    // a burst. Authentication must follow elapsed hardware-counter time.
    if(current>=clock_origin_ms && current-clock_origin_ms>elapsed_ms)
        elapsed_ms=current-clock_origin_ms;
    return elapsed_ms/1000;
}
static char command[256];
static struct history history;
static unsigned command_length, terminal_rows = 16;
static size_t command_excess;
static bool keyboard_line, local_output;
static unsigned wallpaper;
static char setting_status[100];
static bool setting_guest_status;
static const unsigned modes[][2] = {
    {1024, 768}, {1280, 720}, {1600, 900}, {1920, 1080}, {2560, 1440}};
static const char *wallpapers[] = {"流线", "网格", "纯色"};
static const uint32_t BG = 0x111d28, PANEL = 0x1c2b38, FG = 0xe2ebf0, MUTED = 0x9aacba,
                      ACCENT = 0x83d5bc;
static uint32_t blend(uint32_t fg, uint32_t bg, unsigned a) {
    unsigned r = (((fg >> 16) & 255) * a + ((bg >> 16) & 255) * (255 - a)) / 255;
    unsigned g = (((fg >> 8) & 255) * a + ((bg >> 8) & 255) * (255 - a)) / 255;
    unsigned b = ((fg & 255) * a + (bg & 255) * (255 - a)) / 255;
    return (r << 16) | (g << 8) | b;
}
static void pixel(int x, int y, uint32_t color) {
    if (x >= 0 && x < width && y >= 0 && y < height)
        canvas[y * width + x] = color;
}
static void rect(int x, int y, int w, int h, uint32_t color) {
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y, x1 = x + w > width ? width : x + w,
        y1 = y + h > height ? height : y + h;
    for (int j = y0; j < y1; ++j)
        for (int i = x0; i < x1; ++i)
            canvas[j * width + i] = color;
}
static void rounded(int x, int y, int w, int h, uint32_t color) {
    if (w < 12 || h < 12) { rect(x, y, w, h, color); return; }
    rect(x + 6, y, w - 12, h, color);
    rect(x, y + 6, w, h - 12, color);
    for (int j = 0; j < 6; ++j)
        for (int i = 0; i < 6; ++i) {
            unsigned coverage = 0;
            for (int sy = 0; sy < 4; sy++) for (int sx = 0; sx < 4; sx++) {
                int dx = i * 8 + sx * 2 + 1 - 48, dy = j * 8 + sy * 2 + 1 - 48;
                coverage += dx * dx + dy * dy <= 48 * 48;
            }
            int xx[] = {x+i, x+w-1-i}, yy[] = {y+j, y+h-1-j};
            for (unsigned a = 0; a < 2; a++) for (unsigned b = 0; b < 2; b++)
                if (xx[a] >= 0 && xx[a] < width && yy[b] >= 0 && yy[b] < height)
                    pixel(xx[a], yy[b], blend(color, canvas[yy[b]*width+xx[a]], coverage*255/16));
        }
}
static void glyph_draw(int x, int y, const struct glyph *g, unsigned size, uint32_t color) {
    unsigned char bitmap[64 * 64];
    if (!font_unpack(g, bitmap, sizeof bitmap)) return;
    unsigned w = (unsigned)font_scale(g->width, g, size), h = (unsigned)font_scale(g->height, g, size);
    for (unsigned j = 0; j < h; ++j)
        for (unsigned i = 0; i < w; ++i) {
            unsigned a = bitmap[(j * g->height / h) * g->width + i * g->width / w];
            int px = x + font_scale(g->left,g,size) + (int)i, py = y + font_scale(g->top,g,size) + (int)j;
            if (a && px >= 0 && py >= 0 && px < width && py < height)
                pixel(px, py, blend(color, canvas[py * width + px], a));
        }
}
static void text(int x, int y, const char *s, unsigned size, uint32_t color) {
    size_t p = 0, length = strlen(s);
    int advance = 0;
    while (p < length && x + advance / 64 < width - 8) {
        const struct glyph *g = font_find(font_decode(s, length, &p), size);
        if (!g) continue;
        glyph_draw(x + (advance + 32) / 64, y, g, size, color);
        advance += font_advance(g, size);
    }
}
static void text_fit(int x, int y, const char *s, unsigned size, uint32_t color, int limit) {
    if (text_width(s, size) <= limit) { text(x, y, s, size, color); return; }
    size_t p = 0, length = strlen(s);
    int advance = 0, dots = text_width("...", size);
    while (p < length) {
        const struct glyph *g = font_find(font_decode(s, length, &p), size);
        if (!g || (advance + (int)font_advance(g,size) + 32) / 64 + dots > limit) break;
        glyph_draw(x + (advance + 32) / 64, y, g, size, color);
        advance += font_advance(g, size);
    }
    if (dots <= limit) text(x + (advance + 32) / 64, y, "...", size, color);
}
static void numeric(int x, int y, uint64_t n, unsigned size, uint32_t color) {
    char b[24];
    number(b, n);
    text(x, y, b, size, color);
}
static uint32_t pack_color(uint32_t rgb) {
    return (((rgb >> 16) & 255) << boot.fb.red) | (((rgb >> 8) & 255) << boot.fb.green) |
           ((rgb & 255) << boot.fb.blue);
}
static void display_rect(int x, int y, int w, int h) {
    if (w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = (int64_t)x + w > width ? width : x + w;
    int y1 = (int64_t)y + h > height ? height : y + h;
    if (x0 >= x1 || y0 >= y1) return;
    const bool bgr = boot.fb.red == 16 && boot.fb.green == 8 && boot.fb.blue == 0;
    const bool rgb = boot.fb.red == 0 && boot.fb.green == 8 && boot.fb.blue == 16;
    const size_t stride = boot.fb.pitch / sizeof(uint32_t);
    for (int j = y0; j < y1; ++j) {
        const uint32_t *src = canvas + j * width;
        volatile uint32_t *dst = boot.fb.pixels + j * stride;
        /* Keep single 32-bit framebuffer writes and leave row padding alone. */
        if (bgr) {
            for (int i = x0; i < x1; ++i) dst[i] = src[i] & 0xffffff;
        } else if (rgb) {
            for (int i = x0; i < x1; ++i) dst[i] = __builtin_bswap32(src[i] << 8);
        } else {
            for (int i = x0; i < x1; ++i) dst[i] = pack_color(src[i]);
        }
    }
}
static bool cursor_polygon(int x, int y, const int points[7][2]) {
    bool in = false;
    for (unsigned a = 0, b = 6; a < 7; b = a++) {
        int ax = points[a][0]*8, ay = points[a][1]*8;
        int bx = points[b][0]*8, by = points[b][1]*8;
        if ((ay > y) != (by > y) && x < ax + (bx-ax)*(y-ay)/(by-ay)) in = !in;
    }
    return in;
}
/* Only the coverage is constant. Always blend against the current session. */
static struct cursor_coverage {
    uint8_t light, dark;
} coverage[27][20];
static void prepare_cursor(void) {
    static const int outline[7][2] = {{0,0},{0,23},{6,17},{10,26},{14,24},{10,16},{19,16}};
    static const int fill[7][2] = {{1,2},{1,20},{6,15},{11,24},{12,23},{8,15},{16,15}};
    for (int j = 0; j < 27; ++j)
        for (int i = 0; i < 20; ++i) {
            unsigned dark = 0, light = 0;
            for (int sy = 0; sy < 4; sy++) for (int sx = 0; sx < 4; sx++) {
                int xx = i*8+sx*2+1, yy = j*8+sy*2+1;
                if (cursor_polygon(xx,yy,fill)) light++;
                else if (cursor_polygon(xx,yy,outline)) dark++;
            }
            coverage[j][i].light = (uint8_t)light;
            coverage[j][i].dark = (uint8_t)dark;
        }
}
static void cursor(void) {
    for (int j = 0; j < 27; ++j)
        for (int i = 0; i < 20; ++i) {
            int x = cursor_x + i, y = cursor_y + j;
            if (x < 0 || y < 0 || x >= width || y >= height)
                continue;
            unsigned dark = coverage[j][i].dark, light = coverage[j][i].light;
            uint32_t c = canvas[y*width+x], result = 0;
            for (unsigned shift = 0; shift < 24; shift += 8) {
                unsigned channel = (((0xe9f3f5u>>shift)&255)*light +
                                    ((0x101d28u>>shift)&255)*dark +
                                    ((c>>shift)&255)*(16-light-dark))/16;
                result |= channel << shift;
            }
            boot.fb.pixels[(size_t)y * (boot.fb.pitch / 4) + x] = pack_color(result);
        }
    old_x = cursor_x;
    old_y = cursor_y;
    cursor_dirty = false;
}
static void card(int x, int y, int w, const char *title, uint64_t value, const char *unit) {
    rounded(x, y, w, 116, PANEL);
    text(x + 18, y + 12, title, 18, MUTED);
    numeric(x + 18, y + 43, value, 28, FG);
    text(x + 18, y + 84, unit, 18, MUTED);
}
static void line(int x, int y, int w, const char *label, const char *value) {
    text(x, y, label, 18, MUTED);
    text(x + w / 2, y, value, 18, FG);
    rect(x, y + 34, w, 1, 0x2c3641);
}
static void add_line(const char *s) {
    if (!local_output) { log_write("OUT: "); log_write(s); log_write("\n"); }
    size_t length = strlen(s), p = 0;
    do {
        size_t start = p, end = p;
        unsigned advance = 0;
        while (p < length) {
            size_t next = p;
            uint32_t c = font_decode(s,length,&next);
            unsigned a = font_advance(font_find(c,FONT_MONO18),FONT_MONO18);
            if (p > start && (next-start >= HISTORY_BYTES || advance+a > 64*11*64)) break;
            advance += a; p = next; end = p;
        }
        history_push(&history, s + start, end - start);
    } while (p < length);
}
static void add_file_line(const char *s) {
    add_line(s);
    if (!local_output) { log_write("FS: "); log_write(s); log_write("\n"); }
}
static void add_number(const char *label, uint64_t n) {
    char row[100], num[24];
    number(num, n);
    unsigned i = 0;
    while (*label && i < 70)
        row[i++] = *label++;
    for (unsigned j = 0; num[j] && i < 99; ++j)
        row[i++] = num[j];
    row[i] = 0;
    add_line(row);
}
void ui_program_output(const char *s) {
    add_line(s);
    dirty = true;
}
static void setting_message(const char *s) {
    setting_guest_status = false;
    size_t n = strlen(s);
    if (n >= sizeof setting_status)
        n = sizeof setting_status - 1;
    memcpy(setting_status, s, n);
    setting_status[n] = 0;
    dirty = true;
}
static void resolution_text(char *out) {
    number(out, boot.fb.width);
    size_t n = strlen(out);
    out[n++] = 'x';
    number(out + n, boot.fb.height);
}
static bool set_resolution(unsigned w, unsigned h) {
    if (!graphics_mode(w, h)) {
        setting_message("Display mode unavailable on this device.");
        return false;
    }
    ui_init();
    setting_message("分辨率已更新。保存后可在下次启动恢复。");
    return true;
}
static void change_resolution(void) {
    unsigned next = 0;
    for (unsigned i = 0; i < ARRAY_SIZE(modes); ++i)
        if (boot.fb.width == modes[i][0] && boot.fb.height == modes[i][1])
            next = (i + 1) % ARRAY_SIZE(modes);
    for (unsigned attempt = 0; attempt < ARRAY_SIZE(modes); ++attempt) {
        unsigned index = (next + attempt) % ARRAY_SIZE(modes);
        if (set_resolution(modes[index][0], modes[index][1]))
            return;
    }
}
static void change_wallpaper(unsigned n) {
    wallpaper = n;
    setting_message("壁纸已更新。保存后可在下次启动恢复。");
    log_write("SETTINGS: wallpaper=");
    log_dec(wallpaper);
    log_write("\n");
}
static void save_settings(void) {
    unsigned w = boot.fb.width, h = boot.fb.height;
    int e = files_settings(&w, &h, &wallpaper, true);
    setting_message(e == MN_OK      ? "显示设置已保存到个人目录。"
                    : e == MN_RO    ? "磁盘为只读。需要 root 解锁后再保存。"
                    : e == MN_NOENT ? "未挂载 MNFS 磁盘；当前设置在重启后重置。"
                                    : "保存失败；请检查磁盘状态。");
    log_write("SETTINGS: ");
    log_write(e ? mnfs_error(e) : "saved");
    log_write("\n");
}
void ui_load_settings(void) {
    unsigned w, h, background;
    if (files_settings(&w, &h, &background, false) != MN_OK)
        return;
    wallpaper = background;
    if (w == boot.fb.width && h == boot.fb.height)
        dirty = true;
    else if (graphics_mode(w, h))
        ui_init();
    setting_message("已读取 MNFS 磁盘上的显示设置。");
    log_write("SETTINGS: restored wallpaper=");
    log_dec(wallpaper);
    log_write("\n");
}
static void tools_help(const char *cmd) {
    if (streq(cmd,"tools") || streq(cmd,"tools native")) {
        add_line("Native tools: Files, Text editor, Terminal, Monitor, Devices, Settings.");
        add_line("Native executable ABI: static mnOS ELF64 for " MNOS_ARCH ".");
        add_line("exec /ram/bin/hello  /  ps  /  kill PID");
        add_line("Build-host SDK: native/user/api.h; make -C native user-programs");
        add_line("No native network stack, APT, dynamic linker or Linux ABI yet.");
        if (linux_guest_available()) {
            add_line("linux start: boot the bundled software Linux guest in this desktop.");
            add_line("Linux GUI apps: linux open applications. See tools linux for architecture limits.");
        } else add_line(linux_guest_status());
    } else if (streq(cmd,"tools linux")) {
        if (linux_guest_available()) {
            add_line("Open the app center with linux open applications. Use Install or APT.");
            add_line("mnos-gui list / open DESKTOP_ID / run PROGRAM: actual Linux application windows.");
            add_line("Debian riscv64, X11, private persistent disk and VirtIO Ethernet.");
        } else {
            add_line(linux_guest_status());
            add_line("For Debian and APT, use the native ISO with Linux apps.");
        }
        add_line("The separate Linux Edition includes Firefox ESR and official VS Code.");
        add_line("In Linux Edition, as an ordinary user:");
        add_line("  firefox-esr     code .     nano file.txt");
        add_line("  apt search NAME     apt show PACKAGE");
        add_line("  sudo apt update     sudo apt install PACKAGE");
        add_line("  cc file.c -o app     c++ file.cpp -o app     make");
        add_line("  mnos-admin help -cn     mnos-center --ctf");
        add_line("Read help -cn editions for runtime boundaries and permissions.");
    } else add_line("Usage: tools [native|linux]");
}
static void kernel_command(const char *cmd) {
    if (!*cmd || streq(cmd,"help")) command_help("",add_line);
    else if (!strncmp(cmd,"help ",5)) command_help(cmd+5,add_line);
    else if (streq(cmd,"support")) command_help("support",add_line);
    else if (streq(cmd,"support -cn")) command_help("-cn support",add_line);
    else if(streq(cmd,"usb"))usb_list(add_line);
    else if(streq(cmd,"camera")||streq(cmd,"camera status")) {add_line(camera_status());add_number("Completed camera frames: ",camera_frames()->sequence);add_number("Discarded camera frames: ",camera_frames()->dropped);}
    else if(streq(cmd,"camera start")){(void)camera_start();add_line(camera_status());focus_app(5);}
    else if(streq(cmd,"camera stop")){camera_stop();add_line(camera_status());}
    else if (auth_command(cmd, add_line)) {}
    else if (linux_guest_command(cmd,add_line)) {
        if (linux_guest_available() &&
            (streq(cmd,"linux start") || streq(cmd,"linux enable") || streq(cmd,"linux resume") ||
             streq(cmd,"linux restart") || !strncmp(cmd,"linux open ",11) ||
             !strncmp(cmd,"linux convert ",14) || !strncmp(cmd,"linux inspect ",14)))focus_app(7);
    }
    else if(streq(cmd,"system")||!strncmp(cmd,"system ",7)) {
        const char *p=cmd[6]?cmd+7:"status";
        if(streq(p,"status")){kernel_command("info");kernel_command("memory");kernel_command("security");add_line(linux_guest_status());}
        else if(streq(p,"cpu")||streq(p,"memory")||streq(p,"security")||streq(p,"display"))kernel_command(p);
        else if(streq(p,"processes"))kernel_command("ps");
        else if(streq(p,"storage"))kernel_command("disk status");
        else if(streq(p,"guest"))kernel_command("linux status");
        else add_line("Usage: system status|cpu|memory|processes|storage|security|display|guest");
    }
    else if (streq(cmd,"exit")) add_line("No elevated session to leave. Use lock to lock the session.");
    else if (streq(cmd, "info") || streq(cmd,"uname")) {
        add_line("mnOS native / " MNOS_ARCH " / original C + assembly kernel");
        add_line(cpu_brand);
        add_number("Online CPUs: ", cpu_online_count());
    } else if (streq(cmd, "cpu")) {
        add_line(cpu_brand);
        add_number("Discovered CPUs: ", cpu_count());
        add_number("Online CPUs: ", cpu_online_count());
    } else if (streq(cmd,"mem")) {
        add_number("Free physical pages: ", pages_free());
        add_number("Usable physical pages: ", pages_total());
    } else if (streq(cmd, "memory")) {
        add_number("Free physical pages (4 KiB): ", pages_free());
        add_number("Usable physical pages (4 KiB): ", pages_total());
        add_number("Physical address limit (bytes): ", memory_limit());
    } else if (streq(cmd,"uptime")) add_number("Uptime (seconds): ",uptime_seconds());
    else if (streq(cmd,"tasks")) {
        add_number("Task 0 switches: ", tasks[0].switches);
        add_number("Task 1 switches: ", tasks[1].switches);
    } else if (streq(cmd,"security")) {
        add_line("W^X / NX / separate user page tables; kernel-resident desktop.");
        add_line(stack_guard_status());
        add_line(boot.secure_boot ? "Secure Boot: enforced by UEFI at launch"
                                  : "Secure Boot: unverified boot path");
        add_number("Session UID: ",auth_uid());
        add_line(auth_admin()?"Session privilege: root":"Session privilege: ordinary user");
#ifndef __aarch64__
        add_line(cpu_smep?"SMEP: enabled":"SMEP: unavailable");
        add_line(cpu_smap?"SMAP: enabled":"SMAP: unavailable");
#else
        add_line("AArch64 EL0/EL1 separation; user mappings checked by kernel.");
#endif
        add_line("No disk encryption. This status is not a security certification.");
    } else if (streq(cmd,"fonts")) {
        add_number("Supported Unicode scalars: ",font_coverage);
        add_number("Raster metrics: ",font_count);
        add_number("Compressed bitmap bytes: ",font_pixels_size);
        add_line("ASCII 32..126; UTF-8 1..4 bytes; Noto CJK + DejaVu.");
        add_line("Missing glyph: U+FFFD. IME, bidi and complex shaping not implemented.");
    } else if (streq(cmd,"unicode")) {
        add_line("ASCII: ABCDEFGHIJKLMNOPQRSTUVWXYZ abcdefghijklmnopqrstuvwxyz");
        add_line("Digits/punctuation: 0123456789 !@#$%^&*()_+-=[]{};:'\"\\|,.<>/?");
        add_line("中文：自研内核，文件管理，安全与效率。");
        add_line("日本語：こんにちは。 한국어: 안녕하세요.");
        add_line("Latin: café naïve Ångström  Greek: αβγ Ω  Cyrillic: Привет");
        add_line("Symbols: ← → ↑ ↓ ✓ ∑ ∞ ≠ ≤ ≥  Box: ┌─┐ │ └─┘  😀");
    } else if (streq(cmd, "gpu")) add_line(graphics_driver());
    else if (streq(cmd, "devices") || streq(cmd,"pci")) {
        if(!pci_count) add_line("No PCI devices enumerated on this platform.");
        for (unsigned i = 0; i < pci_count; ++i) {
            char row[100]; pci_read_line(i,row,sizeof row); add_line(row);
        }
    } else if (streq(cmd, "test")) {
        add_number("Boot CPU isolation checks: ", test_passed);
        add_line("Per-CPU results are in the serial log; this query does not rerun tests.");
    } else if (streq(cmd, "display")) {
        char mode[32]; resolution_text(mode); add_line(mode);
    } else if (streq(cmd,"display modes")) {
        add_line("Candidate modes: 1024x768 1280x720 1600x900 1920x1080 2560x1440");
        add_line("Only modes supported by this driver and available VRAM can be applied.");
    } else if (!strncmp(cmd, "display ", 8)) {
        bool matched = false;
        for (unsigned i = 0; i < ARRAY_SIZE(modes); ++i) {
            char mode[32]; number(mode,modes[i][0]); size_t n=strlen(mode);
            mode[n++]='x'; number(mode+n,modes[i][1]);
            if (streq(cmd+8,mode)) {
                matched=true;
                add_line(set_resolution(modes[i][0],modes[i][1]) ? "Display mode applied." : "Display mode unavailable.");
                break;
            }
        }
        if(!matched) add_line("Invalid display object. Use help display or kernel display modes.");
    } else if (streq(cmd,"wallpaper")) add_number("Wallpaper ID: ",wallpaper);
    else if (!strncmp(cmd,"wallpaper ",10) && cmd[10]>='0' && cmd[10]<='2' && !cmd[11]) {
        change_wallpaper(cmd[10]-'0'); add_line("Wallpaper applied.");
    } else if (streq(cmd,"save-settings")) {save_settings(); add_line(setting_status);}
    else if (streq(cmd,"disk") || streq(cmd,"disk status")) files_command("fs",add_file_line);
    else if (streq(cmd,"tools") || !strncmp(cmd,"tools ",6)) tools_help(cmd);
    else if (streq(cmd,"clear")) history_clear(&history);
    else if (streq(cmd,"reboot") || streq(cmd,"shutdown")) {
        power_dialog=true;
        if (!ready) add_line("Power menu. R reboots, S powers off, Esc cancels.");
    }
    else if (!files_command(cmd,add_file_line)) add_line("Unknown instruction or invalid object. Type help COMMAND or kernel help.");
}
static void discard_command(void) {
    auth_wipe(command, sizeof command);
    command_length = command_excess = 0;
    keyboard_line = false;
}
static void execute(void) {
    if (command_excess) {
        add_line("Command too long. Nothing was executed.");
        discard_command();
        return;
    }
    while(command_length && command[command_length-1]==' ') command[--command_length]=0;
    size_t skip=0;while(command[skip]==' ')skip++;
    if(skip){for(size_t i=skip;i<=command_length;i++)command[i-skip]=command[i];command_length-=skip;}
    uint64_t before = history.written;
    add_line(command);
    const char *instruction=command;
    if(streq(command,"kernel")) instruction="";
    else if(!strncmp(command,"kernel ",7)) instruction=command+7;
    if(command_length) kernel_command(instruction);
    /* Long manuals start at their first line instead of discarding the beginning. */
    if(!strncmp(instruction,"help",4) || streq(command,"kernel"))
        history_reveal(&history, before, terminal_rows);
    if (!local_output) { log_write("CONSOLE: ");log_write(command);log_write("\n"); }
    discard_command();
}
/* Original kernel-resident desktop: independent windows and a shared canvas.
 * Apps use the same authenticated MNFS service as the native file syscall. */
struct window {
    int x, y, w, h;
    bool open, minimized;
};
static struct window windows[APP_COUNT];
static unsigned order[APP_COUNT] = {0, 1, 2, 3, 4, 5, 6, 7};
static bool layout_ready, menu_open, dragging;
static int drag_dx, drag_dy;
static const char *app_names[] = {"Welcome",  "Files",   "Text editor", "System monitor",
                                  "Terminal", "Devices", "Settings", "Linux apps"};
static const char *linux_actions[]={"applications","desktop","terminal","browser","file-manager","commands"};
static const char *linux_labels[]={"应用中心","图形终端","终端","Firefox","文件管理","帮助"};
static const char *app_desc[] = {"Your native desktop",           "Browse your home folder",
                                 "Create and edit text files",    "Memory and kernel status",
                                 "Commands and native programs",  "USB camera and devices",
                                 "Display, account and security", "Ask before starting Linux"};
static char search[40], notice[120];
static uint64_t notice_until;
static unsigned search_len;
struct file_item {
    char name[256];
    struct mnfs_stat st;
};
static struct file_item items[64];
static unsigned item_count, item_scroll;
static unsigned file_page;
static uint64_t file_visit_count;
static bool item_more;
static int selected = -1;
static char folder[MNFS_PATH], edit_path[MNFS_PATH], edit_buffer[16385];
static size_t edit_size, edit_cursor, edit_scroll;
static bool edit_changed;
static uint64_t edit_inode;
static struct mnfs *edit_volume;
struct file_reference {
    char path[MNFS_PATH];
    struct mnfs *volume;
    uint64_t inode;
    uint32_t uid;
    bool directory, cut;
};
static struct file_reference clipboard, dialog_item;
static char dialog_folder[MNFS_PATH];
static uint64_t file_click_ms;
static int file_click_row = -1;
static int dialog; /* 1 file, 2 directory, 3 delete, 4 discard, 5 save as, 6 rename, 7 paste */
static char dialog_text[256];
static size_t dialog_len;
static bool dialog_replace;
static void copy_string(char *out, size_t cap, const char *in) {
    size_t n = strlen(in);
    if (n >= cap)
        n = cap - 1;
    memcpy(out, in, n);
    out[n] = 0;
}
static void announce(const char *s) {
    copy_string(notice, sizeof notice, s);
    notice_until = uptime_seconds() + 4;
    dirty = true;
    log_write("DESKTOP: ");
    log_write(s);
    log_write("\n");
}
static bool inside(int x, int y, int a, int b, int w, int h) {
    return x >= a && y >= b && x < a + w && y < b + h;
}
static void app_icon(int x, int y, unsigned app, unsigned size) {
    unsigned group = size == 20 ? 0 : size == 24 ? 1 : size == 40 ? 2 : 3;
    if (app == 7) app = 3;
    if (app >= 7) return;
    const struct icon_asset *asset = &icon_assets[group * 7 + app];
    for (unsigned j = 0; j < asset->size; j++) for (unsigned i = 0; i < asset->size; i++) {
        uint32_t c = icon_pixels[asset->offset + j * asset->size + i];
        int px = x + (int)i, py = y + (int)j;
        if (c >> 24 && px >= 0 && px < width && py >= 0 && py < height)
            pixel(px, py, blend(c, canvas[py * width + px], c >> 24));
    }
}
static void icon(int x, int y, unsigned app, bool large) {
    app_icon(x, y, app, large ? 40 : 20);
}
static void button(int x, int y, int w, const char *label, bool on) {
    rounded(x, y, w, 32, on ? 0x30584f : 0x2a3b4a);
    text(x + 10, y + 1, label, 18, on ? ACCENT : FG);
}
static void focus_app(int app) {
    if (!ready || (app == 7 && !linux_guest_available())) return;
    page = app;
    windows[app].open = true;
    windows[app].minimized = false;
    unsigned pos = 0;
    while (pos < APP_COUNT && order[pos] != (unsigned)app)
        pos++;
    for (unsigned i = pos; i + 1 < APP_COUNT; i++)
        order[i] = order[i + 1];
    order[APP_COUNT-1] = app;
    menu_open = false;
    dirty = true;
    log_write("UI: page ");
    log_dec(app);
    log_write("\n");
}
static void launch_app(int app) {
    focus_app(app);
    if(app==7)linux_guest_open("applications",add_line);
}
static void toggle_linux(void) {
    if (!linux_guest_available()) return;
    if(linux_guest_enabled()||linux_guest_prompting()) {
        linux_guest_command("linux disable",add_line);
        if(linux_guest_shutdown_pending()) {
            setting_message("Shutdown requested / 等待 Linux 退出");
            setting_guest_status = true;
        }
        else if(linux_guest_enabled())
            setting_message("Linux busy / 先完成终端任务，再关闭");
        else setting_message("Linux off / 内存已清除");
    } else linux_guest_open("applications",add_line);
    dirty=true;
}
static void home_folder(bool persistent) {
    copy_string(folder, sizeof folder, persistent ? "/disk" : "/ram");
    size_t n = strlen(folder);
    copy_string(folder + n, sizeof folder - n, auth_admin() ? "/root" : "/home/");
    if (!auth_admin()) {
        n = strlen(folder);
        copy_string(folder + n, sizeof folder - n, auth_name());
    }
}
static struct mnfs *gui_volume(const char *full, const char **local, bool write) {
    *local = full;
    struct mnfs *f = files_volume(local);
    return f && auth_path(*local, write) ? f : NULL;
}
static bool list_item(void *unused, const char *name, const struct mnfs_stat *st) {
    (void)unused;
    if (file_visit_count++ < (uint64_t)file_page * ARRAY_SIZE(items)) return true;
    if (item_count == ARRAY_SIZE(items)) {
        item_more = true;
        return false;
    }
    copy_string(items[item_count].name, sizeof items[0].name, name);
    items[item_count++].st = *st;
    return true;
}
static void load_file_page(void) {
    selected = -1;
    item_scroll = 0;
    file_click_row = -1;
    const char *p;
    struct mnfs *f = gui_volume(folder, &p, false);
    int e;
    for (;;) {
        item_count = 0; item_more = false; file_visit_count = 0;
        e = f ? mnfs_list(f, p, list_item, NULL) : MN_NOENT;
        // A terminal operation may empty a later page. Return to page one
        // with one rescan rather than walking an arbitrary number of pages.
        if (!e && !item_count && file_page) { file_page = 0; continue; }
        break;
    }
    if (e)
        announce(mnfs_error(e));
    else {
        notice[0] = 0;
        dirty = true;
        log_write("FILES: folder "); log_write(folder); log_write("\n");
        log_write("FILES: page "); log_dec((uint64_t)file_page + 1); log_write("\n");
    }
}
static void refresh_files(void) { file_page = 0; load_file_page(); }
static void change_file_page(bool next) {
    if (next) { if (!item_more || file_page == UINT32_MAX) return; file_page++; }
    else { if (!file_page) return; file_page--; }
    load_file_page();
}
static bool named_path(char *path, const char *parent, const char *name) {
    size_t a = strlen(parent), b = strlen(name);
    if (a + b + 2 > MNFS_PATH)
        return false;
    memcpy(path, parent, a);
    path[a++] = '/';
    memcpy(path + a, name, b + 1);
    return true;
}
static bool child_path(char *path, const char *name) { return named_path(path, folder, name); }
static bool below_path(const char *path, const char *parent) {
    size_t n = strlen(parent);
    return n && strlen(path) >= n && !memcmp(path, parent, n) && (!path[n] || path[n] == '/');
}
static const char *base_name(const char *path) {
    const char *name = path;
    for (; *path; path++) if (*path == '/') name = path + 1;
    return name;
}
static void clear_clipboard(void) { auth_wipe(&clipboard, sizeof clipboard); }
static bool reference_current(const struct file_reference *ref, bool write) {
    const char *local;
    struct mnfs_stat st;
    struct mnfs *f = gui_volume(ref->path, &local, write);
    if (!auth_logged_in() || ref->uid != auth_uid() || !f || f != ref->volume ||
        mnfs_stat(f, local, &st) || st.inode != ref->inode || st.directory != ref->directory) {
        announce("The selected item changed or is unavailable. Refresh and select it again.");
        return false;
    }
    return true;
}
static bool selection_reference(struct file_reference *ref) {
    if (selected < 0 || selected >= (int)item_count) {
        announce("Select a file or folder first.");
        return false;
    }
    memset(ref, 0, sizeof *ref);
    if (!child_path(ref->path, items[selected].name)) {
        announce("Path is too long."); return false;
    }
    const char *local;
    ref->volume = gui_volume(ref->path, &local, false);
    ref->uid = auth_uid(); ref->inode = items[selected].st.inode;
    ref->directory = items[selected].st.directory;
    return reference_current(ref, false);
}
static void file_operation_log(const char *action, const char *path) {
    log_write("FILES: "); log_write(action); log_write(" "); log_write(path); log_write("\n");
}
static void detach_document(void) {
    edit_path[0] = 0; edit_inode = 0; edit_volume = NULL;
    edit_changed = true;
}
static bool relocated_document(char *path, const char *from, const char *to) {
    path[0] = 0;
    if (!below_path(edit_path, from)) return true;
    const char *suffix = edit_path + strlen(from);
    if (strlen(to) + strlen(suffix) >= MNFS_PATH) {
        announce("The open document's resulting path is too long."); return false;
    }
    copy_string(path, MNFS_PATH, to);
    copy_string(path + strlen(to), MNFS_PATH - strlen(to), suffix);
    return true;
}
static void begin_file_name(int kind, const char *name) {
    dialog = kind;
    copy_string(dialog_text, sizeof dialog_text, name);
    copy_string(dialog_folder, sizeof dialog_folder, folder);
    dialog_len = strlen(dialog_text); dialog_replace = dialog_len != 0;
    file_click_row = -1; dirty = true;
}
static void begin_rename(void) {
    if (selection_reference(&dialog_item)) begin_file_name(6, base_name(dialog_item.path));
}
static void begin_delete(void) {
    if (!selection_reference(&dialog_item)) return;
    if (edit_changed && below_path(edit_path, dialog_item.path)) {
        announce("Save or discard the open document before deleting this item."); return;
    }
    dialog = 3; file_click_row = -1; dirty = true;
}
static void copy_selection(bool cut) {
    struct file_reference ref;
    if (!selection_reference(&ref)) return;
    if (!cut && ref.directory) { announce("Folder copy is not supported. Cut can move a folder on the same volume."); return; }
    clipboard = ref; clipboard.cut = cut;
    announce(cut ? "Item marked to move. Open the destination folder, then Ctrl-V." : "File copied to clipboard. Open the destination folder, then Ctrl-V.");
    file_operation_log(cut ? "cut" : "copy", clipboard.path);
}
static void begin_paste(void) {
    if (!clipboard.path[0]) { announce("Copy or cut an item first."); return; }
    if (!reference_current(&clipboard, clipboard.cut)) { clear_clipboard(); return; }
    dialog_item = clipboard;
    begin_file_name(7, base_name(clipboard.path));
}
static unsigned file_toolbar_columns(const struct window *v) {
    unsigned n = v->w > 40 ? (unsigned)(v->w - 32) / 94 : 1;
    return n > 6 ? 6 : n ? n : 1;
}
static unsigned file_list_y(const struct window *v) { return ((11 + file_toolbar_columns(v) - 1) / file_toolbar_columns(v)) * 40 + 88; }
static unsigned file_visible_rows(const struct window *v) {
    int available = v->h - 52 - (int)file_list_y(v) - 64;
    return available >= 35 ? (unsigned)available / 35 : 1;
}
static bool file_action_enabled(unsigned action) {
    bool has_item = selected >= 0 && selected < (int)item_count;
    if (action == 2 || action == 6 || action == 8 || action == 10) return has_item;
    if (action == 7) return has_item && !items[selected].st.directory;
    if (action == 9) return clipboard.path[0] != 0;
    return true;
}
static void open_file(unsigned index) {
    static char loaded_text[sizeof edit_buffer];
    if (index >= item_count)
        return;
    selected = (int)index;
    struct file_reference ref;
    if (!selection_reference(&ref)) return;
    const char *path = ref.path;
    if (items[index].st.directory) {
        copy_string(folder, sizeof folder, path);
        refresh_files();
        return;
    }
    if (edit_changed) {
        announce("Save your current document before opening another file.");
        focus_app(2);
        return;
    }
    const char *local;
    struct mnfs *f = gui_volume(path, &local, false);
    struct mnfs_stat current;
    int e = f ? mnfs_stat(f, local, &current) : MN_RO;
    if (e) { announce(mnfs_error(e)); return; }
    if (current.size > sizeof edit_buffer - 1) {
        announce("This editor opens text files up to 16 KiB.");
        return;
    }
    size_t got = 0;
    e = mnfs_read(f, local, 0, loaded_text, sizeof loaded_text - 1, &got);
    if (e) {
        auth_wipe(loaded_text, sizeof loaded_text);
        announce(mnfs_error(e));
        return;
    }
    for (size_t i = 0; i < got; i++)
        if ((unsigned char)loaded_text[i] < 32 && loaded_text[i] != '\n' &&
            loaded_text[i] != '\t' && loaded_text[i] != '\r') {
            auth_wipe(loaded_text, sizeof loaded_text);
            announce("Binary file: open it from the terminal.");
            return;
        }
    memcpy(edit_buffer, loaded_text, got);
    auth_wipe(loaded_text, sizeof loaded_text);
    edit_buffer[got] = 0;
    edit_size = got;
    edit_cursor = got;
    edit_scroll = 0;
    copy_string(edit_path, sizeof edit_path, path);
    edit_inode = ref.inode; edit_volume = ref.volume;
    focus_app(2);
    log_write("EDITOR: opened ");
    log_write(edit_path);
    log_write("\n");
}
static void save_document(void) {
    if (!*edit_path) {
        begin_file_name(5, "");
        return;
    }
    const char *local;
    struct mnfs *f = gui_volume(edit_path, &local, true);
    int e = f ? MN_OK : MN_RO;
    if (!e && linux_guest_storage_busy(f, local)) e = MN_BUSY;
    struct mnfs_stat st;
    if (!e) {
        e = mnfs_stat(f, local, &st);
        if (e == MN_NOENT || (!e && (f != edit_volume || st.inode != edit_inode || st.directory))) {
            detach_document();
            begin_file_name(5, "");
            announce("The original file moved or changed. Save this document under a new name.");
            return;
        }
    }
    if (!e)
        e = mnfs_write(f, local, 0, edit_buffer, edit_size);
    if (!e)
        e = mnfs_truncate(f, local, edit_size);
    if (e)
        announce(mnfs_error(e));
    else {
        edit_changed = false;
        refresh_files();
        announce(!memcmp(edit_path, "/disk/", 6) ? "Document saved on the persistent MNFS disk." : "Document saved in temporary RAM; it will be lost on reboot.");
        log_write("EDITOR: saved ");
        log_write(edit_path);
        log_write("\n");
    }
}
static void begin_name(bool directory) {
    if (!directory && edit_changed) {
        announce("Save the open document before creating another.");
        return;
    }
    begin_file_name(directory ? 2 : 1, "");
}
static void finish_dialog(void) {
    if (dialog == 4) {
        auth_wipe(edit_buffer, sizeof edit_buffer);
        edit_path[0] = 0;
        edit_inode = 0; edit_volume = NULL;
        edit_size = edit_cursor = edit_scroll = 0;
        edit_changed = false;
        windows[2].open = false;
        page = -1;
        dialog = 0;
        dirty = true;
        return;
    }
    if (dialog == 3) {
        if (!reference_current(&dialog_item, true)) { dialog = 0; return; }
        bool opened = below_path(edit_path, dialog_item.path);
        if (opened && edit_changed) {
            announce("Save or discard the open document before deleting this item."); dialog = 0; return;
        }
        const char *p;
        struct mnfs *f = gui_volume(dialog_item.path, &p, true);
        int e = !f ? MN_RO : linux_guest_storage_busy(f, p) ? MN_BUSY : mnfs_remove(f, p);
        if (e) announce(mnfs_error(e));
        else {
            if (opened) detach_document();
            if (below_path(clipboard.path, dialog_item.path)) clear_clipboard();
            file_operation_log("deleted", dialog_item.path);
            refresh_files();
            announce(opened ? "Item deleted. The open document is now an unsaved copy." : "Item deleted.");
        }
        dialog = 0;
        dirty = true;
        return;
    }
    if (!dialog_len || streq(dialog_text, ".") || streq(dialog_text, "..")) {
        announce("Enter a file name.");
        return;
    }
    for (size_t i = 0; i < dialog_len; i++)
        if (dialog_text[i] == '/' || (unsigned char)dialog_text[i] < 32 || (unsigned char)dialog_text[i] == 127) {
            announce("A name cannot contain '/' or control characters.");
            return;
        }
    char path[MNFS_PATH];
    const char *p;
    if (!named_path(path, dialog_folder, dialog_text)) {
        announce("Path is too long.");
        return;
    }
    if (dialog == 6 || dialog == 7) {
        bool move = dialog == 6 || dialog_item.cut;
        if (!reference_current(&dialog_item, move)) {
            if (dialog == 7) clear_clipboard();
            dialog = 0; return;
        }
        char changed_path[MNFS_PATH];
        if (move && !relocated_document(changed_path, dialog_item.path, path)) return;
        int e = move ? files_move(dialog_item.path, path) : files_copy(dialog_item.path, path);
        if (e) { announce(mnfs_error(e)); return; }
        if (move) {
            if (changed_path[0]) copy_string(edit_path, sizeof edit_path, changed_path);
            if (below_path(clipboard.path, dialog_item.path)) clear_clipboard();
        }
        file_operation_log(dialog == 6 ? "renamed" : move ? "moved" : "copied", path);
        const char *result = dialog == 6 ? "Item renamed." : move ? "Item moved." : "File copied.";
        dialog = 0; refresh_files(); announce(result); return;
    }
    struct mnfs *f = gui_volume(path, &p, true);
    int e = !f ? MN_RO : linux_guest_storage_busy(f, p) ? MN_BUSY : mnfs_create(f, p, dialog == 2);
    if (e) {
        announce(mnfs_error(e));
        return;
    }
    if (dialog == 5) {
        copy_string(edit_path, sizeof edit_path, path);
        struct mnfs_stat st;
        e = mnfs_stat(f, p, &st);
        if (e) { announce(mnfs_error(e)); return; }
        edit_inode = st.inode; edit_volume = f;
        dialog = 0;
        save_document();
        return;
    }
    if (dialog == 1) {
        edit_buffer[0] = 0;
        edit_size = edit_cursor = edit_scroll = 0;
        edit_changed = false;
        copy_string(edit_path, sizeof edit_path, path);
        struct mnfs_stat st;
        e = mnfs_stat(f, p, &st);
        if (e) { announce(mnfs_error(e)); return; }
        edit_inode = st.inode; edit_volume = f;
        focus_app(2);
    }
    dialog = 0;
    refresh_files();
    dirty = true;
}
static void folder_up(void) {
    char original[MNFS_PATH];
    copy_string(original, sizeof original, folder);
    size_t n = strlen(folder);
    while (n && folder[n - 1] != '/')
        n--;
    if (n > 0)
        folder[n - 1] = 0;
    const char *p;
    if (!gui_volume(folder, &p, false) || !strcmp(folder, "/disk") || !strcmp(folder, "/ram"))
        copy_string(folder, sizeof folder, original);
    refresh_files();
}
static void file_action(unsigned action) {
    file_click_row = -1;
    if (!file_action_enabled(action)) return;
    if (action == 0) { const char *p = "/disk"; home_folder(files_volume(&p) != NULL); refresh_files(); }
    else if (action == 1) folder_up();
    else if (action == 2) open_file((unsigned)selected);
    else if (action == 3) begin_name(false);
    else if (action == 4) begin_name(true);
    else if (action == 5) refresh_files();
    else if (action == 6) begin_rename();
    else if (action == 7) copy_selection(false);
    else if (action == 8) copy_selection(true);
    else if (action == 9) begin_paste();
    else if (action == 10) begin_delete();
}
static bool search_match(const char *s) {
    if (!search_len)
        return true;
    for (; *s; s++) {
        unsigned j = 0;
        while (j < search_len && s[j]) {
            char c = s[j];
            if (c >= 'A' && c <= 'Z')
                c += 32;
            if (c != search[j])
                break;
            j++;
        }
        if (j == search_len)
            return true;
    }
    return false;
}
/* Rendering, keyboard selection and pointer hit testing must agree. */
static bool menu_match(unsigned app) {
    return (app != 7 || linux_guest_available()) && search_match(app_names[app]);
}
static void fill_wallpaper(void) {
    /* Redraw the entire canvas. A login form has no panel of its own to
     * overwrite a previous user's task names, clock or account name. */
    const unsigned w = (unsigned)width, h = (unsigned)height;
    if (!w || !h) return;
    const unsigned area = w * h;
    if (wallpaper == 2) {
        for (unsigned i = 0; i < area; ++i) canvas[i] = BG;
        return;
    }
    /* At most 55 colours per row. The last column at depth >= d is
     * w - ceil(d * area / step). ui_init bounds area * 54 to 199065600.
     * Keep the original integer rounding without a division per pixel. */
    uint32_t palette[55];
    for (unsigned d = 0; d <= 54; ++d)
        palette[d] = ((12 + d / 5) << 16) | ((25 + d / 2) << 8) | (38 + d);
    for (unsigned y = 0; y < h; ++y) {
        uint32_t *row = canvas + y * w;
        const unsigned step = (h - y) * 54;
        unsigned x = 0;
        for (unsigned d = step / h; d; --d) {
            const unsigned end = w - (area * d - 1) / step;
            while (x < end) row[x++] = palette[d];
        }
        while (x < w) row[x++] = palette[0];
    }
}
static void background(void) {
    fill_wallpaper();
    if (wallpaper == 0)
        for (int n = 0; n < 8; n++)
            for (int x = 0; x < width; x++) {
                int64_t dx = x - width / 2,
                        yf = ((int64_t)height / 2 + 120 + n * 27) * 256 - dx * dx * 256 / 5040;
                int y = (int)(yf / 256);
                unsigned alpha = (unsigned)(yf & 255);
                uint32_t c = n % 2 ? 0x5184a0 : 0x79b7a7;
                if (y >= 36 && y + 1 < height) {
                    pixel(x, y, blend(c, canvas[y * width + x], (255 - alpha) * 85 / 255));
                    pixel(x, y + 1, blend(c, canvas[(y + 1) * width + x], alpha * 85 / 255));
                }
            }
    if (wallpaper == 1) {
        for (int x = 0; x < width; x += 48)
            rect(x, 36, 1, height - 36, 0x203746);
        for (int y = 36; y < height; y += 48)
            rect(0, y, width, 1, 0x203746);
    }
    text(width - 215, height - 92, "mnOS", 28, 0x86aaaf);
    text(width - 215, height - 48, "NATIVE DESKTOP", 18, 0x648490);
    const unsigned shortcuts[] = {1, 2, 4, 6};
    for (unsigned i = 0; i < 4; i++) {
        int y = 77 + (int)i * 98;
        app_icon(40, y, shortcuts[i], 48);
        text(64 - text_width(app_names[shortcuts[i]], 16) / 2,
             y + 49, app_names[shortcuts[i]], 16, FG);
    }
}
static void editor_content(struct window *v) {
    int x = v->x + 18, y = v->y + 47, w = v->w - 36;
    button(x, y, 75, "New", false);
    button(x + 85, y, 85, "Save", edit_changed);
    text(x + 185, y + 1, edit_changed ? "Unsaved changes" : !*edit_path ? "New document" : !memcmp(edit_path, "/ram/", 5) ? "Saved in RAM (temporary)" : "Saved on disk", 18,
         edit_changed ? 0xe9bb73 : MUTED);
    char path[75];
    copy_string(path, sizeof path, *edit_path ? edit_path : "New document");
    text_fit(x, y + 40, path, 16, MUTED, w);
    rounded(x, y + 77, w, v->h - 155, 0x101b25);
    unsigned rows = (unsigned)(v->h - 178) / 25;
    if (!rows) rows = 1;
    struct text_cell caret = text_caret(edit_buffer, edit_size, edit_cursor, w - 32);
    if (caret.row < edit_scroll) edit_scroll = caret.row;
    if (caret.row >= edit_scroll + rows) edit_scroll = caret.row - rows + 1;
    struct text_layout layout = {.s=edit_buffer, .length=edit_size, .width=w-32, .size=18};
    struct text_cell cell;
    while (text_next(&layout, &cell)) {
        if (cell.row >= edit_scroll + rows) break;
        if (cell.row >= edit_scroll) {
            int xx = x + 14 + (cell.x + 32) / 64;
            int yy = y + 82 + (int)(cell.row - edit_scroll) * 25;
            if (cell.code && cell.code != '\n' && cell.code != '\r' && cell.code != '\t')
                glyph_draw(xx, yy, font_find(cell.code, 18), 18, FG);
            if (cell.byte == edit_cursor) rect(xx, yy + 3, 1, 21, ACCENT);
        }
    }
    text(x, v->y + v->h - 32, "Ctrl-S save   Ctrl-N new   Arrow keys move   Esc desktop", 16,
         MUTED);
}
static void window_content(unsigned app) {
    struct window *v = &windows[app];
    int x = v->x + 20, y = v->y + 52, w = v->w - 40;
    for (int spread = 8; spread > 0; spread--)
        for (int yy = v->y + 5; yy < v->y + v->h + spread + 5; yy++)
            for (int xx = v->x - spread; xx < v->x + v->w + spread; xx++) {
                if (xx == v->x && yy < v->y + v->h) xx += v->w;
                if (xx >= 0 && xx < width && yy >= 36 && yy < height)
                    pixel(xx, yy, blend(0x050d14, canvas[yy*width+xx], 13));
            }
    rounded(v->x, v->y, v->w, v->h, page == (int)app ? 0x466071 : 0x304352);
    rounded(v->x+1, v->y+1, v->w-2, v->h-2, PANEL);
    rect(v->x + 1, v->y + 35, v->w - 2, 1, 0x354452);
    app_icon(v->x+13, v->y+7, app, 20);
    text(v->x+42, v->y+4, app_names[app], 16, page == (int)app ? FG : MUTED);
    rect(v->x+v->w-74, v->y+18, 11, 1, MUTED);
    for (int i = 0; i < 9; i++) {
        pixel(v->x+v->w-34+i, v->y+13+i, MUTED);
        pixel(v->x+v->w-34+i, v->y+21-i, MUTED);
    }
    if (app == 0) {
        text(x + 8, y + 8, "A desktop of our own.", 28, FG);
        text(x + 8, y + 60, "mnOS / original C and assembly kernel", 18, ACCENT);
        text(x + 8, y + 109, "Open files. Write a note. Change your workspace.", 18, MUTED);
        const unsigned quick[] = {1, 2, 4, 6};
        for (unsigned i = 0; i < 4; i++) {
            int xx = x + (i % 2) * (w / 2), yy = y + 165 + (i / 2) * 96;
            rounded(xx, yy, w / 2 - 12, 82, 0x253746);
            icon(xx + 14, yy + 22, quick[i], true);
            text(xx + 68, yy + 12, app_names[quick[i]], 18, FG);
            text(xx + 68, yy + 40,
                 i == 0   ? "Your saved documents"
                 : i == 1 ? "A simple native editor"
                 : i == 2 ? "help / help -cn"
                          : "Make it yours",
                 16, MUTED);
        }
        const char *p = "/disk";
        bool installed = files_volume(&p) != NULL;
        text(x, y + 391,
             installed ? "Storage: persistent MNFS volume mounted"
                       : "Storage: temporary session. Use the installer to keep files.",
             18, installed ? ACCENT : 0xe9bb73);
    } else if (app == 1) {
        const char *labels[] = {"Home", "Up", "Open", "New file", "Folder", "Refresh", "Rename", "Copy", "Cut", "Paste", "Delete"};
        unsigned cols = file_toolbar_columns(v), list_y = file_list_y(v), toolbar_h = list_y - 88;
        for (unsigned i = 0; i < ARRAY_SIZE(labels); i++) {
            int bx = x + (int)(i % cols) * 94, by = y + (int)(i / cols) * 40;
            bool enabled = file_action_enabled(i);
            rounded(bx, by, 86, 32, enabled ? 0x2a3b4a : 0x21313e);
            text_fit(bx + 9, by + 4, labels[i], 16, enabled ? FG : 0x657889, 68);
        }
        text_fit(x, y + (int)toolbar_h + 2, folder, 16, ACCENT, w);
        text_fit(x, y + (int)toolbar_h + 27,
            !memcmp(folder, "/disk/", 6) ? "Persistent MNFS disk - files survive a normal shutdown." : "Temporary RAM - files are lost when the system restarts.",
            16, !memcmp(folder, "/disk/", 6) ? MUTED : 0xe9bb73, w);
        text(x + 12, y + (int)list_y - 30, "NAME", 16, MUTED);
        text(x + w - 150, y + (int)list_y - 30, "SIZE (bytes)", 16, MUTED);
        rect(x, y + (int)list_y - 8, w, 1, 0x354452);
        unsigned visible = file_visible_rows(v);
        for (unsigned i = item_scroll; i < item_count && i < item_scroll + visible; i++) {
            int yy = y + (int)list_y + (int)(i - item_scroll) * 35;
            if ((int)i == selected)
                rounded(x, yy, w, 34, 0x31534d);
            icon(x + 10, yy + 7, items[i].st.directory ? 1 : 2, false);
            text_fit(x + 42, yy + 1, items[i].name, 18, FG, w - 212);
            if (items[i].st.directory)
                text(x + w - 150, yy + 1, "Folder", 18, MUTED);
            else
                numeric(x + w - 150, yy + 1, items[i].st.size, 18, MUTED);
        }
        if (!item_count)
            text_fit(x + 12, y + (int)list_y + 15, "This folder is empty. Create your first file.", 18, MUTED, w - 24);
        char state[100], count[24];
        copy_string(state, sizeof state, "Page "); number(count, (uint64_t)file_page + 1);
        copy_string(state + strlen(state), sizeof state - strlen(state), count);
        copy_string(state + strlen(state), sizeof state - strlen(state), " / "); number(count, item_count);
        copy_string(state + strlen(state), sizeof state - strlen(state), count);
        copy_string(state + strlen(state), sizeof state - strlen(state), item_more ? " items / more available" : " items / last page");
        if (clipboard.path[0]) copy_string(state + strlen(state), sizeof state - strlen(state), clipboard.cut ? " / Move ready" : " / Copy ready");
        text_fit(x, v->y + v->h - 59, state, 16, MUTED, w - 176);
        for (unsigned i = 0; i < 2; i++) {
            int bx = x + w - 160 + (int)i * 84;
            bool enabled = i ? item_more : file_page != 0;
            rounded(bx, v->y + v->h - 64, 76, 28, enabled ? 0x2a3b4a : 0x21313e);
            text(bx + 12, v->y + v->h - 62, i ? "Next ]" : "Prev [", 16, enabled ? FG : 0x657889);
        }
        text_fit(x, v->y + v->h - 30, "Click selects / Enter opens / R rename / X delete / Ctrl-C X V clipboard", 16, MUTED, w);
    } else if (app == 2)
        editor_content(v);
    else if (app == 3) {
        int cw = (w - 20) / 3;
        card(x, y, cw, "Online CPUs", cpu_online_count(), "detected at startup");
        card(x + cw + 10, y, cw, "Free RAM", pages_free() * PAGE / (1 << 20), "MiB");
        card(x + 2 * (cw + 10), y, cw, "Boot checks", test_passed, "passed / 8");
        line(x, y + 145, w, "Kernel", "mnOS original / " MNOS_ARCH);
        line(x, y + 192, w, "User", auth_name());
        line(x, y + 239, w, "Protection", "Separate page tables / W^X / NX");
        line(x, y + 286, w, "File system", "MNFS / CoW / CRC32C");
        text(x, y + 353, "Native processes: use ps and exec in Terminal.", 18, MUTED);
        text(x, y + 390, "Desktop services currently run inside the kernel.", 18, MUTED);
    } else if (app == 4) {
        rounded(x, y, w, v->h - 87, 0x0c1720);
        text_fit(x + 14, y + 5, auth_name(), FONT_MONO18, ACCENT, w - 28);
        unsigned max = (unsigned)(v->h - 174) / 25;
        terminal_rows = max;
        unsigned end = history.count > history.scroll ? history.count-history.scroll : 0;
        unsigned start = end > max ? end-max : 0;
        for (unsigned i = start; i < end; i++) {
            text_fit(x + 14, y + 40 + (int)(i - start) * 25, history_line(&history, i), FONT_MONO18, FG, w - 28);
        }
        text(x + 14, v->y + v->h - 61, ">", FONT_MONO18, ACCENT);
        size_t view = (size_t)(w - 65) / text_width("M", FONT_MONO18);
        const char *visible = command_excess ? "Command too long" :
            command_length > view ? command + command_length - view : command;
        text(x + 36, v->y + v->h - 61, visible, FONT_MONO18, FG);
        rect(x + 36 + text_width(visible, FONT_MONO18), v->y + v->h - 57, 1, 20, ACCENT);
    } else if (app == 5) {
        text(x,y,"USB camera",28,FG);
        button(x,y+50,170,"Start camera",camera_active());button(x+182,y+50,140,"Stop",false);
        text_fit(x,y+94,camera_status(),18,ACCENT,w);
        const struct uvc_mode *mode=camera_mode();const struct uvc_frames *frames=camera_frames();
        int area_h=v->h-230;rounded(x,y+130,w,area_h,0x071018);
        if(mode&&frames->sequence&&camera_active()) {
            int draw_w=w,draw_h=(int)((unsigned)w*mode->height/mode->width);
            if(draw_h>area_h){draw_h=area_h;draw_w=(int)((unsigned)draw_h*mode->width/mode->height);}
            for(int yy=0;yy<draw_h;++yy){const uint8_t *row=frames->ready+(unsigned)yy*mode->height/(unsigned)draw_h*mode->width*2;
                for(int xx=0;xx<draw_w;++xx)pixel(x+(w-draw_w)/2+xx,y+130+(area_h-draw_h)/2+yy,uvc_yuy2_pixel(row,(unsigned)xx*mode->width/(unsigned)draw_w));}
        } else text_fit(x+16,y+150,"Connect a USB UVC camera, then select Start camera.",16,MUTED,w-32);
        text_fit(x,v->y+v->h-36,"Local preview · camera stops when the session locks",16,MUTED,w);
    } else if (app == 7) {
        button(x,y,102,"开启",linux_guest_enabled());
        button(x+112,y,102,"暂停",false);
        button(x+224,y,102,"继续",false);
        button(x+336,y,102,"关闭",false);
        int step=w/(int)ARRAY_SIZE(linux_actions);
        for(unsigned i=0;i<ARRAY_SIZE(linux_actions);i++)button(x+(int)i*step,y+42,step-8,linux_labels[i],false);
        text_fit(x,y+81,linux_guest_status(),16,ACCENT,w);
        rounded(x,y+115,w,v->h-207,0x0c1720);
        if(linux_guest_graphical()) {
            int dw=w,dh=w*768/1024,area=v->h-207;
            if(dh>area){dh=area;dw=dh*1024/768;}
            uint32_t pixels[1024],painted=0;
            for(int row=0;row<dh;row++)if(linux_guest_pixels((unsigned)row*768/(unsigned)dh,pixels,1024))
                for(int col=0;col<dw;col++) {
                    uint32_t color=pixels[(unsigned)col*1024/(unsigned)dw]&0xffffff;painted|=color;
                    pixel(x+(w-dw)/2+col,y+115+(area-dh)/2+row,color);
                }
            if(!painted) {
                text_fit(x+14,y+132,"Starting Linux graphics... / 正在启动 Linux 图形环境",18,FG,w-28);
                text_fit(x+14,y+165,"Open Terminal to view startup messages. / 终端可查看启动日志",16,MUTED,w-28);
                unsigned count=linux_guest_lines(),first=count>4?count-4:0;
                for(unsigned i=first;i<count;i++)
                    text_fit(x+14,y+205+(int)(i-first)*23,linux_guest_line(i),FONT_MONO18,MUTED,w-28);
            }
        } else {
        unsigned rows=(unsigned)(v->h-222)/23,count=linux_guest_lines();
        unsigned first=count>rows?count-rows:0;
        for(unsigned i=first;i<count;i++)
            text_fit(x+12,y+120+(int)(i-first)*23,linux_guest_line(i),FONT_MONO18,FG,w-24);
        }
        text_fit(x,v->y+v->h-32,"Debian riscv64 · APT / X11 · F5 返回宿主 · 软件渲染",16,MUTED,w);
    } else {
        text(x, y, "System settings", 28, FG);
        text(x+242, y+10, "系统设置", 18, MUTED);
        char mode[32];
        resolution_text(mode);
        line(x, y + 62, w, "Display", graphics_driver());
        button(x, y + 116, 235, "Resolution / R", false);
        text(x + 264, y + 116, mode, 18, FG);
        button(x, y + 168, 235, "Wallpaper / W", false);
        text(x + 264, y + 168, wallpapers[wallpaper], 18, FG);
        button(x, y + 220, 235, "Save settings / S", true);
        button(x + 264, y + 220, 235, "Support / H", false);
        button(x, y + 291, 145, "Lock session", false);
        button(x + 160, y + 291, 145, "Power", false);
        button(x + 320,y + 291,235,!auth_factors_available()?"2FA: Full edition":auth_factor_enabled()?"Disable 2FA / A":"Enable 2FA / A",auth_factor_enabled());
        text_fit(x, y + 258, setting_guest_status ? linux_guest_status() : setting_status, 16, MUTED,w);
        if (linux_guest_available()) {
            button(x,y+342,235,"Linux apps / L",linux_guest_enabled());
            text(x+264,y+342,linux_guest_shutdown_pending()?"Shutting down":
                 linux_guest_enabled()?"On for this login":"Off",18,ACCENT);
            text_fit(x,y+381,"Save your files before requesting a Linux shutdown.",18,MUTED,w);
            text_fit(x,y+419,"Opening a Linux app asks for permission after each login.",16,MUTED,w);
        } else {
            text_fit(x,y+342,linux_guest_status(),18,FG,w);
            text_fit(x,y+381,"For Debian and APT, choose the native installer with Linux apps.",16,MUTED,w);
        }
    }
}
static int task_width(void) {
    unsigned count = 0;
    for (unsigned i = 0; i < APP_COUNT; i++) count += windows[i].open;
    int w = (width - 365) / (int)(count ? count : 1);
    return w > 150 ? 150 : w;
}
static void draw(void) {
    background();
    if (auth_prompting()) {
        bool enrollment=*auth_setup_secret()||*auth_recovery_code();
        int box_height=*auth_setup_secret()?560:enrollment?450:370;
        int w = width > 850 ? 780 : width - 50, x = (width - w) / 2, y = (height - box_height) / 2;
        rounded(x, y, w, box_height, PANEL);
        text(x + 28, y + 17, "mnOS / Welcome", 28, FG);
        text_fit(x + 28, y + 75, auth_status(), 18, MUTED,w-56);
        text_fit(x + 28, y + 131, auth_prompt(), 18, ACCENT,w-56);
        rounded(x + 28, y + 185, w - 56, 52, 0x101b25);
        text(x + 42, y + 194, auth_input(), 18, FG);
        text(x + 28, y + 267, "Enter to continue     Esc to return to sign in", 18, MUTED);
        if(enrollment) {
            if(*auth_setup_secret()) {
                uint8_t temporary[qrcodegen_BUFFER_LEN_FOR_VERSION(10)],qr[qrcodegen_BUFFER_LEN_FOR_VERSION(10)];
                if(qrcodegen_encodeText(auth_setup_uri(),temporary,qr,qrcodegen_Ecc_MEDIUM,1,10,qrcodegen_Mask_AUTO,true)) {
                    int size=qrcodegen_getSize(qr),scale=180/(size+8),edge=(size+8)*scale,left=x+(w-edge)/2;
                    rect(left,y+302,edge,edge,0xffffff);
                    for(int row=0;row<size;++row)for(int col=0;col<size;++col)
                        if(qrcodegen_getModule(qr,col,row))rect(left+(col+4)*scale,y+302+(row+4)*scale,scale,scale,0x000000);
                }
                auth_wipe(temporary,sizeof temporary);auth_wipe(qr,sizeof qr);
                text(x+28,y+488,"Manual entry / Base32 / Time-based (SHA1)",16,ACCENT);
                text_fit(x+28,y+518,auth_setup_secret(),FONT_MONO18,FG,w-56);
            } else {
                text(x+28,y+324,"One-use recovery code",18,ACCENT);
                text_fit(x+28,y+362,auth_recovery_code(),FONT_MONO18,FG,w-56);
                text(x+28,y+406,"Keep this private. It will not be printed in logs.",16,MUTED);
            }
        }
        display_rect(0, 0, width, height);
        dirty = false;
        return;
    }
    for (unsigned i = 0; i < APP_COUNT; i++)
        if (windows[order[i]].open && !windows[order[i]].minimized)
            window_content(order[i]);
    rect(0, 0, width, 36, 0x101923);
    app_icon(12, 6, 0, 24);
    text(45, 4, "Applications", 16, FG);
    unsigned slot = 0;
    int task = task_width();
    for (unsigned i = 0; i < APP_COUNT; i++)
        if (windows[i].open) {
            int x = 185 + (int)slot++ * task;
            if (page == (int)i && !windows[i].minimized)
                rect(x, 1, task - 4, 34, 0x293b47);
            app_icon(x + 7, 8, i, 20);
            if (task > 65) text_fit(x + 34, 4, app_names[i], 16, FG, task - 42);
            if (page == (int)i && !windows[i].minimized)
                rect(x + 7, 33, task - 18, 2, ACCENT);
        }
    text_fit(width - 171, 4, auth_name(), 16, MUTED, 86);
    char uptime[16];
    uint64_t minutes = uptime_seconds() / 60;
    painted_minutes = minutes;
    number(uptime, minutes / 60);
    size_t clock_end = strlen(uptime);
    uptime[clock_end++] = ':';
    uptime[clock_end++] = '0' + minutes % 60 / 10;
    uptime[clock_end++] = '0' + minutes % 10;
    uptime[clock_end] = 0;
    text(width - 70, 4, uptime, 16, MUTED);
    if (menu_open) {
        rounded(8, 44, 370, 540, 0x20313f);
        text(26, 54, "Applications", 28, FG);
        rounded(22, 106, 341, 38, 0x101c28);
        text(33, 110, search_len ? search : "Type to search...", 18, search_len ? FG : MUTED);
        unsigned row = 0;
        for (unsigned i = 0; i < APP_COUNT; i++)
            if (menu_match(i)) {
                int y = 160 + (int)row++ * 48;
                app_icon(27, y + 3, i, 40);
                text(80, y, app_names[i], 18, FG);
                text_fit(80, y + 24, app_desc[i], 16, MUTED, 280);
            }
        if (!row)
            text(26, 166, "No matching applications", 18, MUTED);
        if (!linux_guest_available())
            text_fit(26, 509, "Native only / Linux apps not included", 16, MUTED, 334);
        text(25, 554, row ? "Esc close / Enter open first result" : "Esc close", 16, MUTED);
    }
    if (*notice) {
        int w = text_width(notice, 16) + 32;
        if (w > width - 32) w = width - 32;
        rounded(width - w - 16, height - 48, w, 32, 0x2c414a);
        text_fit(width - w, height - 46, notice, 16, FG, w - 32);
    }
    if (power_dialog || dialog) {
        int dw = width < 682 ? width - 32 : 650, dh = power_dialog ? 230 : 300;
        int x = (width - dw) / 2, y = (height - dh) / 2;
        bool names = dialog < 3 || dialog == 5 || dialog == 6 || dialog == 7;
        rounded(x, y, dw, dh, 0x304454);
        text(x + 24, y + 15,
             power_dialog  ? "Power"
             : dialog == 5 ? "Save document"
             : dialog == 1 ? "New text file"
             : dialog == 2 ? "New folder"
             : dialog == 3 ? "Delete selected item?"
             : dialog == 6 ? "Rename item"
             : dialog == 7 ? (dialog_item.cut ? "Move item" : "Paste file")
                           : "Discard unsaved changes?",
             28, FG);
        if (power_dialog)
            text(x + 24, y + 81, "R restart   S power off   Esc cancel", 18, FG);
        else if (names) {
            rounded(x + 24, y + 76, dw - 48, 45, 0x101b25);
            if (dialog_replace && dialog_len) rounded(x + 32, y + 82, dw - 64, 32, 0x31534d);
            text_fit(x + 36, y + 81, dialog_text, 18, FG, dw - 72);
            text(x + 24, y + 133, "In:", 16, MUTED);
            text_fit(x + 56, y + 133, dialog_folder, 16, ACCENT, dw - 80);
            text_fit(x + 24, y + 166, "Type a name / Ctrl-U clear / Enter confirm / Esc cancel", 16, MUTED, dw - 48);
            if (dialog == 6 || dialog == 7)
                text_fit(x + 24, y + 194, "Same volume only. An existing name will not be overwritten.", 16, MUTED, dw - 48);
        } else {
            text_fit(x + 24, y + 81, dialog == 3 ? dialog_item.path : "The open document has unsaved changes.", 18, FG, dw - 48);
            text_fit(x + 24, y + 133, "Enter confirms / Esc keeps your files", 18, MUTED, dw - 48);
        }
        if (!power_dialog) {
            const char *action = dialog == 3 ? "Delete" : dialog == 4 ? "Discard" : dialog == 6 ? "Rename" : dialog == 7 ? "Paste" : dialog == 5 ? "Save" : "Create";
            button(x + 24, y + dh - 54, 150, action, true);
            button(x + 184, y + dh - 54, 150, "Cancel", false);
        }
    }
    if(linux_guest_prompting()) {
        int x=(width-650)/2,y=(height-280)/2;
        rounded(x,y,650,280,0x304454);
        text(x+24,y+26,"是否开启 Linux 模拟？",18,ACCENT);
        text(x+24,y+76,"即将打开：",18,MUTED);
        text_fit(x+136,y+76,linux_guest_requested_app(),18,ACCENT,480);
        text(x+24,y+116,"开启后运行 Linux 内核和所选程序。",18,FG);
        text(x+24,y+151,"本次登录有效，可随时在设置中关闭。",18,MUTED);
        button(x+24,y+211,280,"开启并打开 / Enter",true);
        button(x+326,y+211,280,"取消 / Esc",false);
    }
    display_rect(0, 0, width, height);
    cursor();
    dirty = false;
}
void ui_init(void) {
    if(!clock_started) {
        clock_origin_ms=usb_millis();
        clock_started=true;
    }
    if (!boot.fb.pixels || !boot.fb.width || !boot.fb.height ||
        boot.fb.width > 2560 || boot.fb.height > 1440) {
        ready = false;
        page = 4;
        log_write("CONSOLE: serial terminal, graphical display unavailable\n");
        return;
    }
    width = (int)boot.fb.width;
    height = (int)boot.fb.height;
    prepare_cursor();
    int w = width > 1100 ? 900 : width - 176, h = height > 740 ? 590 : height - 104;
    for (unsigned i = 0; i < APP_COUNT; i++) {
        windows[i].x = (width > 1100 ? (width - w) / 2 : 144) + (int)(i % 3) * 12;
        windows[i].y = 58 + (int)(i % 3) * 16;
        windows[i].w = w;
        windows[i].h = h;
    }
    if (!layout_ready) {
        windows[0].open = true;
        page = 0;
        layout_ready = true;
    }
    ready = true;
    cursor_x = width / 2;
    cursor_y = height / 2;
    dirty = true;
    draw();
}
static void sync_session(void) {
    process_session_check();
    static uint32_t last_user = UINT32_MAX;
    if (auth_uid() != last_user) {
        if(camera_active())camera_stop();
        linux_guest_clear();
        last_user = auth_uid();
        history_clear(&history);
        discard_command();
        auth_wipe(edit_buffer, sizeof edit_buffer);
        edit_size = edit_cursor = edit_scroll = 0;
        edit_changed = false;
        auth_wipe(edit_path, sizeof edit_path);
        auth_wipe(folder, sizeof folder);
        edit_inode = 0; edit_volume = NULL;
        clear_clipboard();
        auth_wipe(&dialog_item, sizeof dialog_item);
        auth_wipe(dialog_folder, sizeof dialog_folder);
        auth_wipe(dialog_text, sizeof dialog_text);
        auth_wipe(items, sizeof items);
        item_count = item_scroll = file_page = 0; selected = -1;
        dialog_len = 0; dialog_replace = false; file_click_row = -1;
        wallpaper = 0;
        power_dialog = false;
        menu_open = dragging = false;
        dialog = 0;
        auth_wipe(search, sizeof search);
        search_len = 0;
        auth_wipe(notice, sizeof notice);
        auth_wipe(setting_status, sizeof setting_status);
        setting_guest_status = false;
        for (unsigned i = 0; i < APP_COUNT; i++) {
            windows[i].open = false;
            windows[i].minimized = false;
        }
        if (auth_logged_in()) files_session();
        if (!ready) {
            page = 4;
            if (auth_logged_in()) log_write("SERIAL READY: native terminal / " MNOS_ARCH "\n");
        } else if (auth_logged_in()) {
            ui_load_settings();
            const char *p = "/disk";
            home_folder(files_volume(&p) != NULL);
            refresh_files();
            focus_app(0);
            log_write("DESKTOP READY: original native GUI / ");
            log_write(MNOS_ARCH);
            log_write("\n");
        }
        dirty = true;
    }
}
static bool periodic_redraw(uint64_t seconds, uint64_t tick, bool login_form) {
    /* Input and authentication transitions mark dirty separately. The form
     * has no live desktop content. Keep polling all devices and auth timers. */
    if (login_form) return false;
    if (page == 7 && windows[7].open && !windows[7].minimized && tick % 10 == 0)
        return true;
    if (tick % PIT_HZ) return false;
    if (seconds / 60 != painted_minutes) return true;
    /* Monitor, terminal, camera, settings and Linux may change in the
     * background. Welcome, file view and editor redraw on explicit events. */
    for (unsigned i = 3; i < APP_COUNT; ++i)
        if (windows[i].open && !windows[i].minimized) return true;
    return false;
}
void ui_tick(void) {
    const uint64_t seconds=uptime_seconds();
    if (*notice && seconds >= notice_until) {
        notice[0] = 0;
        dirty = true;
    }
    auth_tick(seconds);
    sync_session();
    usb_poll();
    static uint64_t last_camera_frame;
    if(last_camera_frame!=camera_frames()->sequence){last_camera_frame=camera_frames()->sequence;if(windows[5].open)dirty=true;}
    static const char *last_prompt, *last_status;
    if (last_prompt != auth_prompt() || last_status != auth_status()) {
        last_prompt = auth_prompt();
        last_status = auth_status();
        dirty = true;
        log_write("AUTH: ");
        log_write(last_status);
        log_write("\nAUTH PROMPT: ");
        log_write(last_prompt);
        log_write("\n");
    }
    linux_guest_tick();
    if (!ready) return;
    if (!dirty && periodic_redraw(seconds, ticks, auth_prompting())) dirty = true;
    if (dirty && ticks % 5 == 0)
        draw();
    else if (cursor_dirty && ticks % 3 == 0) {
        display_rect(old_x, old_y, 20, 27);
        cursor();
    }
}
static void dispatch_key(char key, bool serial) {
    /* Expire before consuming a queued command, even after a slow timer tick.
     * A previous byte in the same UART batch may have changed the session. */
    bool expired = auth_expire(uptime_seconds());
    sync_session();
    if (expired) return;
    if (auth_prompting()) {
        auth_key(key);
        dirty = true;
        return;
    }
    unsigned char k = (unsigned char)key;
    dirty = true;
    if(linux_guest_prompting()) {
        if(key==27)linux_guest_confirm(false,add_line);
        else if(key=='\n'||key=='\r') {
            if(linux_guest_confirm(true,add_line))focus_app(7);
        }
        return;
    }
    if (power_dialog) {
        if ((key == 'r' || key == 'R' || key == 's' || key == 'S') && linux_guest_enabled()) {
            power_dialog = false;
            focus_app(4);
            add_line("Linux is still running. Save its files and use linux stop before powering off this machine.");
            add_line("Linux 仍在运行。请先保存文件并执行 linux stop，再关闭或重启宿主。");
            return;
        }
        if (key == 'r' || key == 'R')
            reboot();
        else if (key == 's' || key == 'S')
            power_off();
        else if (key == 27)
            power_dialog = false;
        return;
    }
    if (dialog) {
        if (key == 27)
            dialog = 0;
        else if (key == '\n' || key == '\r')
            finish_dialog();
        else if ((k == 21 || k == 1) && (dialog < 3 || dialog >= 5)) {
            if (k == 21) { dialog_len = 0; dialog_text[0] = 0; dialog_replace = false; }
            else dialog_replace = true;
        } else if (key == '\b' || key == 127) {
            if (dialog_replace) { dialog_len = 0; dialog_text[0] = 0; dialog_replace = false; }
            else if (dialog_len)
                dialog_text[--dialog_len] = 0;
        } else if ((dialog < 3 || dialog >= 5) && key >= 32 && key < 127 && (dialog_replace || dialog_len < sizeof dialog_text - 1)) {
            if (dialog_replace) { dialog_len = 0; dialog_replace = false; }
            dialog_text[dialog_len++] = key;
            dialog_text[dialog_len] = 0;
        }
        return;
    }
    if (k >= 0x81 && k <= 0x87) {
        if (!ready) return;
        focus_app(k - 0x81);
        if (page == 1)
            refresh_files();
        return;
    }
    if (menu_open) {
        if (key == 27)
            menu_open = false;
        else if (key == '\n' || key == '\r') {
            for (unsigned i = 0; i < APP_COUNT; i++)
                if (menu_match(i)) {
                    launch_app(i);
                    if (page == 1)
                        refresh_files();
                    break;
                }
        } else if (key == '\b' || key == 127) {
            if (search_len)
                search[--search_len] = 0;
        } else if (key >= 32 && key < 127 && search_len < sizeof search - 1) {
            search[search_len++] = key >= 'A' && key <= 'Z' ? key + 32 : key;
            search[search_len] = 0;
        }
        return;
    }
    if(page==7&&linux_guest_graphical()&&key==27){linux_guest_key(27);return;}
    if (key == 27) {
        page = -1;
        for (unsigned i = 0; i < APP_COUNT; i++)
            windows[i].minimized = true;
        return;
    }
    if (page == 2) {
        if (k == 19) {
            save_document();
            return;
        }
        if (k == 14) {
            begin_name(false);
            return;
        }
        if (k == 0x90) {
            edit_cursor = text_previous(edit_buffer, edit_cursor);
            return;
        }
        if (k == 0x91) {
            font_decode(edit_buffer, edit_size, &edit_cursor);
            return;
        }
        if (k == 0x92 || k == 0x93) {
            int wrap = windows[2].w - 68;
            struct text_cell c = text_caret(edit_buffer, edit_size, edit_cursor, wrap);
            if (k == 0x93 || c.row)
                edit_cursor = text_hit(edit_buffer, edit_size,
                    k == 0x92 ? c.row - 1 : c.row + 1, c.x, wrap);
            return;
        }
        if (key == '\b' || key == 127) {
            if (edit_cursor) {
                size_t previous = text_previous(edit_buffer, edit_cursor);
                size_t removed = edit_cursor - previous;
                for (size_t i = edit_cursor; i <= edit_size; i++)
                    edit_buffer[i - removed] = edit_buffer[i];
                edit_cursor = previous;
                edit_size -= removed;
                edit_changed = true;
            }
        } else if ((key >= 32 && key < 127) || key == '\n' || key == '\r' || key == '\t') {
            if (edit_size >= sizeof edit_buffer - 1) {
                announce("Document reached the editor's 16 KiB capacity.");
                return;
            }
            for (size_t i = edit_size + 1; i > edit_cursor; i--)
                edit_buffer[i] = edit_buffer[i - 1];
            edit_buffer[edit_cursor++] = key == '\r' ? '\n' : key;
            edit_size++;
            edit_changed = true;
        }
        return;
    }
    if (page == 7) {
        linux_guest_key(k);
        return;
    }
    if (page == 4) {
        if (k == 0x92) {if (history.scroll + terminal_rows < history.count) ++history.scroll; return;}
        if (k == 0x93) {if (history.scroll) --history.scroll; return;}
        /* Do not mirror a keyboard command or its synchronous output to UART.
         * A serial newline must not turn a partially local line public. */
        if (!serial) keyboard_line = true;
        local_output = keyboard_line;
        if (key == '\n' || key == '\r')
            execute();
        else if (key == 27) discard_command();
        else if (key == '\t' && !command_excess) {command_complete(command,sizeof command,add_line);command_length=strlen(command);}
        else if (key == '\b' || key == 127) {
            if (command_excess) --command_excess;
            else if (command_length)
                command[--command_length] = 0;
        } else if (key >= 32 && key < 127) {
            if (command_length == sizeof command - 1) {
                if (command_excess < SIZE_MAX) ++command_excess;
            } else {
                command[command_length++] = key;
                command[command_length] = 0;
            }
        }
        local_output = false;
        return;
    }
    if (page == 1) {
        file_click_row = -1;
        if (key == 'n' || k == 14)
            begin_name(false);
        else if (key == 'd')
            begin_name(true);
        else if (key == 'r' || k == 18)
            begin_rename();
        else if (key == 'x' || k == 127)
            begin_delete();
        else if (k == 3)
            copy_selection(false);
        else if (k == 24)
            copy_selection(true);
        else if (k == 22)
            begin_paste();
        else if (k == 12)
            refresh_files();
        else if (key == '[' || key == ']')
            change_file_page(key == ']');
        else if (key == '\b')
            folder_up();
        else if ((key == '\n' || key == '\r') && selected >= 0)
            open_file((unsigned)selected);
        else if (k == 0x92 || k == 0x93) {
            if (item_count) {
                if (selected < 0) selected = k == 0x92 ? 0 : -1;
                if (k == 0x92 && selected > 0)
                    selected--;
                if (k == 0x93 && selected + 1 < (int)item_count)
                    selected++;
                if (selected < (int)item_scroll)
                    item_scroll = (unsigned)selected;
                unsigned visible = file_visible_rows(&windows[1]);
                if (selected >= (int)(item_scroll + visible))
                    item_scroll = (unsigned)selected - visible + 1;
                char path[MNFS_PATH];
                if (selected >= 0 && child_path(path, items[selected].name)) file_operation_log("selected", path);
            }
        }
    }
    if (page == 6) {
        if(key=='a'||key=='A') {auth_command(auth_factor_enabled()?"2fa disable":"2fa enable",add_line);return;}
        if (key == 'r')
            change_resolution();
        else if (key == 'w')
            change_wallpaper((wallpaper + 1) % ARRAY_SIZE(wallpapers));
        else if (key == 's')
            save_settings();
        else if (key == 'h' || key == 'H') {
            focus_app(4); command_help("support",add_line);
        }
        else if (key == 'l' || key == 'L') {
            toggle_linux();return;
        }
    }
    if (key == 't')
        focus_app(4);
    else if (key == 'f') {
        focus_app(1);
        refresh_files();
    } else if (key == 'e')
        focus_app(2);
    else if (key == 'p')
        power_dialog = true;
    else if (key == 'm') {
        menu_open = true;
        search_len = 0;
        search[0] = 0;
    }
}
void ui_key(char key) { dispatch_key(key, false); }
void ui_serial_key(char key) { dispatch_key(key, true); }
void ui_pointer(int x, int y, bool pressed) {
    if (!ready) return;
    if (pressed) {
        bool expired = auth_expire(uptime_seconds());
        sync_session();
        if (expired) return;
    }
    if (x < 0)
        x = 0;
    if (y < 0)
        y = 0;
    if (x >= width)
        x = width - 1;
    if (y >= height)
        y = height - 1;
    cursor_x = x;
    cursor_y = y;
    cursor_dirty = true;
    if (auth_prompting()) {
        left_down = pressed;
        return;
    }
    if(linux_guest_prompting()) {
        dragging=false;
        if(pressed&&!left_down) {
            int dx=(width-650)/2,dy=(height-280)/2;
            if(inside(x,y,dx+24,dy+211,280,32)) {
                if(linux_guest_confirm(true,add_line))focus_app(7);
            } else if(inside(x,y,dx+326,dy+211,280,32))linux_guest_confirm(false,add_line);
            dirty=true;
        }
        left_down=pressed;return;
    }
    if (dialog) {
        dragging = false;
        if (pressed && !left_down) {
            int dw = width < 682 ? width - 32 : 650, dx = (width - dw) / 2, dy = (height - 300) / 2;
            if (inside(x, y, dx + 24, dy + 246, 150, 32)) finish_dialog();
            else if (inside(x, y, dx + 184, dy + 246, 150, 32)) dialog = 0;
            dirty = true;
        }
        left_down = pressed; return;
    }
    if(page==7&&!menu_open&&!dragging&&!power_dialog&&!dialog&&linux_guest_graphical()) {
        struct window *v=&windows[7];int w=v->w-40,area=v->h-207,dw=w,dh=w*768/1024;
        if(dh>area){dh=area;dw=dh*1024/768;}
        int sx=v->x+20+(w-dw)/2,sy=v->y+52+115+(area-dh)/2;
        if(inside(x,y,sx,sy,dw,dh)){
            linux_guest_pointer((unsigned)(x-sx)*1024/(unsigned)dw,(unsigned)(y-sy)*768/(unsigned)dh,pressed);
            left_down=pressed;return;
        }
        if(!pressed&&left_down)linux_guest_pointer(0,0,false);
    }
    if (dragging) {
        if (!pressed)
            dragging = false;
        else if (page >= 0) {
            struct window *v = &windows[page];
            v->x = x - drag_dx;
            v->y = y - drag_dy;
            if (v->x < 0)
                v->x = 0;
            if (v->x + v->w > width)
                v->x = width - v->w;
            if (v->y < 37)
                v->y = 37;
            if (v->y + v->h > height)
                v->y = height - v->h;
            dirty = true;
        }
    }
    if (pressed && !left_down && !power_dialog && !dialog) {
        if (y < 36) {
            if (x < 180) {
                menu_open = !menu_open;
                search_len = 0;
                search[0] = 0;
                dirty = true;
                if (menu_open)
                    log_write("DESKTOP: launcher opened by pointer\n");
            } else {
                unsigned slot = 0;
                for (unsigned i = 0; i < APP_COUNT; i++)
                    if (windows[i].open) {
                        int task = task_width();
                        if (inside(x, y, 185 + (int)slot * task, 0, task - 4, 36)) {
                            focus_app(i);
                            break;
                        }
                        slot++;
                    }
            }
        } else if (menu_open) {
            unsigned row = 0;
            bool found = false;
            for (unsigned i = 0; i < APP_COUNT; i++)
                if (menu_match(i)) {
                    if (inside(x, y, 20, 160 + (int)row * 48, 340, 48)) {
                        launch_app(i);
                        if (page == 1)
                            refresh_files();
                        found = true;
                        break;
                    }
                    row++;
                }
            if (!found && !inside(x, y, 8, 44, 370, 540))
                menu_open = false;
            dirty = true;
        } else {
            int hit = -1;
            for (int z = APP_COUNT-1; z >= 0; z--) {
                unsigned a = order[z];
                struct window *v = &windows[a];
                if (v->open && !v->minimized && inside(x, y, v->x, v->y, v->w, v->h)) {
                    hit = (int)a;
                    break;
                }
            }
            if (hit < 0) {
                const unsigned apps[] = {1, 2, 4, 6};
                for (unsigned i = 0; i < 4; i++)
                    if (inside(x, y, 15, 72 + (int)i * 98, 100, 90)) {
                        focus_app(apps[i]);
                        if (page == 1)
                            refresh_files();
                    }
            } else {
                focus_app(hit);
                struct window *v = &windows[hit];
                int xx = x - v->x - 20, yy = y - v->y - 52;
                if (y < v->y + 35) {
                    if (x >= v->x + v->w - 48) {
                        if (hit == 2 && edit_changed)
                            dialog = 4;
                        else {
                            if(hit==5)camera_stop();
                            v->open = false;
                            page = -1;
                        }
                    } else if (x >= v->x + v->w - 90) {
                        v->minimized = true;
                        page = -1;
                    } else {
                        dragging = true;
                        drag_dx = x - v->x;
                        drag_dy = y - v->y;
                    }
                } else if (hit == 0) {
                    const unsigned a[] = {1, 2, 4, 6};
                    for (unsigned i = 0; i < 4; i++)
                        if (inside(xx, yy, (int)(i % 2) * ((v->w - 40) / 2),
                                   165 + (int)(i / 2) * 96, (v->w - 40) / 2 - 12, 82)) {
                            focus_app(a[i]);
                            if (page == 1)
                                refresh_files();
                            break;
                        }
                } else if (hit == 7) {
                    if(yy>=0 && yy<32) {
                        const char *action=xx<102?"linux start":xx<214?"linux pause":xx<326?"linux resume":xx<438?"linux stop":NULL;
                        if(action)linux_guest_command(action,add_line);
                    } else if(yy>=42&&yy<74&&xx>=0) {
                        unsigned step=(unsigned)(v->w-40)/ARRAY_SIZE(linux_actions),app=(unsigned)xx/step;
                        if(app<ARRAY_SIZE(linux_actions)&&(unsigned)xx%step<step-8)linux_guest_open(linux_actions[app],add_line);
                    }
                } else if (hit == 5) {
                    if(yy>=50&&yy<82){if(xx>=0&&xx<170)(void)camera_start();else if(xx>=182&&xx<322)camera_stop();dirty=true;}
                } else if (hit == 1) {
                    unsigned cols = file_toolbar_columns(v), list_y = file_list_y(v);
                    if (y >= v->y + v->h - 64 && y < v->y + v->h - 36 && xx >= v->w - 200 && xx < v->w - 40) {
                        int column = xx - (v->w - 200);
                        if (column < 76) change_file_page(false);
                        else if (column >= 84) change_file_page(true);
                    } else if (yy >= 0 && yy < (int)list_y - 88 && xx >= 0 && xx < (int)cols * 94 && xx % 94 < 86 && yy % 40 < 32) {
                        unsigned action = (unsigned)yy / 40 * cols + (unsigned)xx / 94;
                        if (action < 11) file_action(action);
                    } else if (xx >= 0 && xx < v->w - 40 && yy >= (int)list_y && yy < (int)(list_y + file_visible_rows(v) * 35)) {
                        unsigned i = item_scroll + (unsigned)(yy - (int)list_y) / 35;
                        if (i < item_count) {
                            uint64_t now = usb_millis();
                            bool open = selected == (int)i && file_click_row == (int)i && now >= file_click_ms && now - file_click_ms <= 450;
                            selected = (int)i;
                            file_click_row = (int)i; file_click_ms = now;
                            char path[MNFS_PATH];
                            if (child_path(path, items[i].name)) file_operation_log("selected", path);
                            if (open) { file_click_row = -1; open_file(i); }
                        }
                    }
                } else if (hit == 2) {
                    if (yy >= -5 && yy < 30) {
                        if (xx < 75) begin_name(false);
                        else if (xx < 170) save_document();
                    } else if (y >= v->y+129 && y < v->y+v->h-78 &&
                               x >= v->x+32 && x < v->x+v->w-18) {
                        size_t row = edit_scroll + (unsigned)(y-v->y-129) / 25;
                        edit_cursor = text_hit(edit_buffer, edit_size, row,
                                               (x-v->x-32)*64, v->w-68);
                    }
                } else if (hit == 6) {
                    if (yy >= 116 && yy < 148 && xx < 235)
                        change_resolution();
                    else if (yy >= 168 && yy < 200 && xx < 235)
                        change_wallpaper((wallpaper + 1) % 3);
                    else if (yy >= 220 && yy < 252 && xx < 235)
                        save_settings();
                    else if (yy >= 220 && yy < 252 && xx >= 264 && xx < 499) {
                        focus_app(4); command_help("support",add_line);
                    }
                    else if (yy >= 291 && yy < 323) {
                        if (xx < 145)
                            auth_lock();
                        else if (xx < 305)
                            power_dialog = true;
                        else if(xx>=320&&xx<555)auth_command(auth_factor_enabled()?"2fa disable":"2fa enable",add_line);
                    } else if(yy>=342&&yy<374&&xx>=0&&xx<235&&linux_guest_available())toggle_linux();
                }
                dirty = true;
            }
        }
    }
    left_down = pressed;
}
void ui_panic(const char *message) {
    if (!ready)
        return;
    rect(0, 0, width, height, 0x251e24);
    text(40, 40, "mnOS / kernel stopped", 28, 0xf4bdba);
    text(40, 110, message, 18, FG);
    text(40, 165, "See the serial console for fault details.", 18, MUTED);
    display_rect(0, 0, width, height);
}
