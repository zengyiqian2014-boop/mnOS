/* SPDX-License-Identifier: GPL-3.0-or-later
 * Original graphical UEFI installer. Firmware services are used only while
 * installing; the installed image exits boot services into the mnOS kernel.
 * No Linux, shell, Python, network or external installer runs in this image. */
#include "disk_layout.h"
#include "efi.h"
#include "storage.h"
#include "keyboard.h"
#include "boot-option.h"
#include "mnfs.h"
#include "font.h"
extern const uint8_t system_payload[], system_payload_end[];
static const struct guid rng_guid = {
    0x3152bca5, 0xeade, 0x433d, {0x86, 0x2e, 0xc0, 0x1c, 0xdc, 0x29, 0x1f, 0x44}};
static struct system_table *system;
bool mnos_efi_verified;
static struct services *bs;
static void *self;
static struct storage storage;
static struct target targets[16];
enum { VISIBLE_ROWS = 4, ROW_TOP = 168, ROW_STEP = 52, ROW_HEIGHT = 46 };
static bool too_long;
static unsigned count, chosen, stage, percent;
static struct gop *video;
static uint32_t *pixels;
static unsigned width, height, pitch, format;
static char confirm[6];
static const char *message;
static bool chinese;
static bool first_boot = true, boot_recorded;
static const char *tr(const char *en, const char *zh) {
    return chinese ? zh : en;
}
static unsigned used;
static uint8_t bounce[65536] __attribute__((aligned(4096)));
static bool failed;
struct pointer_state {
    int32_t x, y, z;
    uint8_t left, right;
};
struct pointer {
    void *reset;
    status (*state)(void *, struct pointer_state *);
    void *event, *mode;
};
struct absolute_state {
    uint64_t x, y, z;
    uint32_t buttons;
};
struct absolute_mode {
    uint64_t minx, miny, minz, maxx, maxy, maxz;
    uint32_t attributes;
};
struct absolute {
    void *reset;
    status (*state)(void *, struct absolute_state *);
    void *event;
    struct absolute_mode *mode;
};
static struct pointer *mouse;
static struct absolute *tablet;
static int mouse_x = 400, mouse_y = 300;
static bool mouse_down, mouse_visible;
static uint64_t data_blocks,data_start;
static void decimal(char *p, uint64_t n) {
    char b[24];
    unsigned k = 0;
    do {
        b[k++] = '0' + n % 10;
        n /= 10;
    } while (n);
    unsigned i = 0;
    while (k)
        p[i++] = b[--k];
    p[i] = 0;
}
static unsigned first_row(void) {
    return (chosen / VISIBLE_ROWS) * VISIBLE_ROWS;
}
/* Maximum length is under 80 ASCII bytes, including the largest capacity
 * and MMIO address. The same text identifies the disk on both screens. */
static void disk_label(char line[100], unsigned index) {
    const struct target *t = &targets[index];
    const char *label = tr("Disk ", "磁盘 ");
    memcpy(line, label, strlen(label));
    decimal(line + strlen(label), index + 1);
    size_t pos = strlen(line);
    memcpy(line + pos, "   /   ", 7);
    decimal(line + pos + 7, t->sectors / 2048);
    pos = strlen(line);
    memcpy(line + pos, " MiB   /   ", 11);
    pos += 11;
    if (storage.arm64) {
        memcpy(line + pos, "VirtIO MMIO", 12);
        if (t->location) {
            pos += 11;
            memcpy(line + pos, " 0x", 3);
            pos += 3;
            unsigned shift = 60;
            while (shift && !(t->location >> shift)) shift -= 4;
            for (;;) {
                line[pos++] = "0123456789ABCDEF"[(t->location >> shift) & 15];
                if (!shift) break;
                shift -= 4;
            }
            line[pos] = 0;
        }
    } else {
        const char *channel = t->location >= 2 ? tr("IDE secondary ", "IDE 次通道 ") :
                                                tr("IDE primary ", "IDE 主通道 ");
        const char *unit = t->location & 1 ? tr("slave", "从盘") : tr("master", "主盘");
        memcpy(line + pos, channel, strlen(channel));
        memcpy(line + pos + strlen(channel), unit, strlen(unit) + 1);
    }
}
static void log_message(const char *s) {
    uint16_t out[256];
    unsigned i = 0;
    size_t n = strlen(s), p = 0;
    while (p < n && i < 252) {
        uint32_t c = font_decode(s, n, &p);
        out[i++] = c <= 0xffff ? (uint16_t)c : 0xfffd;
    }
    out[i++] = '\r';
    out[i++] = '\n';
    out[i] = 0;
    system->out->print(system->out, out);
}
static uint32_t rgb(uint32_t c) {
    return format ? c : ((c & 255) << 16) | (c & 0xff00) | ((c >> 16) & 255);
}
static void rect(int x, int y, int w, int h, uint32_t c) {
    if (!pixels)
        return;
    for (int j = y; j < y + h && j < (int)height; j++)
        if (j >= 0)
            for (int i = x; i < x + w && i < (int)width; i++)
                if (i >= 0)
                    pixels[(size_t)j * pitch + i] = rgb(c);
}
static void text(int x, int y, const char *s, unsigned size, uint32_t c) {
    if (!pixels)
        return;
    size_t p = 0, length = strlen(s);
    int advance = 0;
    while (p < length && x + advance / 64 < (int)width - 20) {
        const struct glyph *g = font_find(font_decode(s, length, &p), size);
        unsigned char bitmap[64 * 64];
        if (!font_unpack(g, bitmap, sizeof bitmap))
            continue;
        for (unsigned j = 0; j < g->height; j++)
            for (unsigned i = 0; i < g->width; i++) {
                int px = x + (advance + 32) / 64 + g->left + (int)i,
                    py = y + g->top + (int)j;
                unsigned a = bitmap[j * g->width + i];
                if (a && px >= 0 && py >= 0 && px < (int)width && py < (int)height) {
                    uint32_t bg = rgb(pixels[(size_t)py * pitch + px]);
                    unsigned r = (((c >> 16) & 255) * a + ((bg >> 16) & 255) * (255 - a)) / 255,
                             gc = (((c >> 8) & 255) * a + ((bg >> 8) & 255) * (255 - a)) / 255,
                             b = ((c & 255) * a + (bg & 255) * (255 - a)) / 255;
                    pixels[(size_t)py * pitch + px] = rgb((r << 16) | (gc << 8) | b);
                }
            }
        advance += g->advance;
    }
}
static void centered(int x, int y, int span, const char *s, uint32_t c) {
    text(x + (span - text_width(s, 18)) / 2, y, s, 18, c);
}
static void disk_row(int x, int y, unsigned index, bool selected) {
    /* The stripe and the filled indicator convey selection without relying
     * on color alone. The label comes from the reviewed disk snapshot. */
    uint32_t key = selected ? 0x7fe3c6 : 0x71899c;
    rect(x, y, 760, ROW_HEIGHT, selected ? 0x183d40 : 0x152633);
    if (selected) rect(x, y, 4, ROW_HEIGHT, key);
    rect(x + 18, y + 14, 25, 18, key);
    rect(x + 20, y + 16, 21, 9, 0x10202c);
    rect(x + 36, y + 27, 4, 3, 0x10202c);
    char label[100];
    disk_label(label, index);
    text(x + 60, y + 10, label, 18, selected ? 0xf0fffa : 0xc3d4e3);
    if (selected) {
        rect(x + 724, y + 16, 14, 14, key);
        rect(x + 727, y + 19, 8, 8, 0x183d40);
        rect(x + 729, y + 21, 4, 4, key);
    }
}
static void draw_pointer(void) {
    if (mouse_visible)
        for (int n = 0; n < 15; n++)
            rect(mouse_x, mouse_y + n, n / 2 + 1, 1, 0xe2ebf0);
}
/* The boot writer owns the first half of the bar. Readback is comparable
 * in cost to writing on IDE, and must finish before we can report success. */
static const char *progress_label(unsigned n) {
    if (!n) return tr("Checking target disk", "正在核对目标磁盘");
    if (n < 48) return tr("Writing boot files", "正在写入启动文件");
    if (n < 50) return tr("Writing disk layout", "正在写入磁盘分区");
    if (n == 50) return tr("Setting up the file system", "正在设置文件系统");
    if (n < 99) return tr("Reading back and verifying boot files", "正在读回并校验启动文件");
    return tr("Checking the file system", "正在校验文件系统");
}
static void draw_progress(int x, int y) {
    char number[8];
    decimal(number, percent);
    memcpy(number + strlen(number), "%", 2);
    rect(x, y + 301, 760, 7, 0x2b4050);
    rect(x, y + 301, 760 * (int)percent / 100, 7, 0x86e8cb);
    rect(x, y + 328, 760, 54, 0x0b1722);
    text(x, y + 334, number, 28, 0xeff6fc);
    text(x + 108, y + 342, progress_label(percent), 18, 0xb1c3d1);
}
static void draw(void) {
    if (!pixels)
        return;
    const uint32_t ink = 0xeff6fc, dim = 0xb1c3d1, mint = 0x86e8cb, warn = 0xffc994;
    rect(0, 0, width, height, 0x0b1722);
    int x = (int)width / 2 - 380, y = (int)height / 2 - 290;
    rect(x, y + 12, 5, 16, mint);
    rect(x + 9, y + 6, 5, 22, mint);
    rect(x + 18, y + 12, 5, 16, mint);
    text(x + 36, y + 4, storage.arm64 ? "mnOS   /   ARM64" : "mnOS   /   AMD64", 18, ink);
    const char *trust = mnos_efi_verified ?
        tr("Secure Boot enforced", "安全启动已强制启用") :
        tr("Standard image   /   Boot unverified", "普通镜像   /   未验证启动签名");
    int right = x + (stage == 0 ? 612 : 760);
    text(right - text_width(trust, 18), y + 4, trust, 18, mnos_efi_verified ? mint : warn);
    rect(x, y + 49, 760, 1, 0x2e4150);
    rect(x, y + 519, 760, 1, 0x2e4150);
    if (stage == 0) {
        rect(x + 632, y, 128, 36, 0x1b3041);
        centered(x + 632, y + 5, 128, tr("L   中文", "L   English"), mint);
        text(x, y + 72, tr("Install mnOS", "安装 mnOS"), 28, ink);
        text(x, y + 119, tr("Choose the disk for the native kernel and desktop.",
                             "选择要安装自研内核和桌面的磁盘。"), 18, dim);
        if (count) {
            unsigned first = first_row();
            for (unsigned i = first; i < count && i < first + VISIBLE_ROWS; i++)
                disk_row(x, y + ROW_TOP + (int)(i - first) * ROW_STEP, i, i == chosen);
            rect(x + 524, y + 402, 236, 46, mint);
            centered(x + 524, y + 412, 236, tr("Enter   Review disk", "Enter   核对磁盘"), 0x0b2623);
            text(x, y + 410, tr("Up / Down   Select disk", "上 / 下方向键   选择磁盘"), 18, ink);
            if (count > VISIBLE_ROWS) {
                char number[16];
                decimal(number, chosen + 1);
                memcpy(number + strlen(number), " / ", 4);
                decimal(number + strlen(number), count);
                text(x + 328, y + 410, number, 18, mint);
            }
            text(x, y + 469, first_boot ?
                 tr("[x]   U   Start mnOS first in UEFI. Keep all other boot entries.",
                    "[x]   U   将 mnOS 设为 UEFI 第一启动项，保留其他启动项。") :
                 tr("[ ]   U   Keep the current UEFI boot order.",
                    "[ ]   U   保持原有 UEFI 启动顺序。"), 18, mint);
        } else {
            text(x, y + 205, tr("No supported writable disk detected.", "未找到支持的可写磁盘。"), 18, warn);
            text(x, y + 251, storage.arm64 ?
                 tr("Use a VirtIO MMIO disk with 512-byte sectors.", "请选择扇区大小为 512 字节的 VirtIO MMIO 磁盘。") :
                 tr("Use an IDE disk in compatibility mode with 512-byte sectors.",
                    "请选择兼容模式的 IDE 磁盘，扇区大小须为 512 字节。"), 18, dim);
            char minimum[64];
            const char *prefix = tr("Minimum capacity   ", "最低容量   ");
            memcpy(minimum, prefix, strlen(prefix));
            decimal(minimum + strlen(prefix), (storage.minimum + 2047) / 2048);
            memcpy(minimum + strlen(minimum), " MiB", 5);
            text(x, y + 297, minimum, 18, dim);
        }
        text(x, y + 541, tr("R   Rescan disks", "R   重新检测磁盘"), 18, mint);
        text(x + 246, y + 541, tr("B   Try mnOS without installing", "B   试用 mnOS，暂不安装"), 18, mint);
    } else if (stage == 1) {
        text(x, y + 72, tr("Erase this disk and install mnOS?", "确认抹掉此磁盘并安装 mnOS？"), 28, ink);
        text(x, y + 119, tr("All partitions and files on this disk will be lost.",
                             "此磁盘上的所有分区和文件都将被删除，无法撤销。"), 18, warn);
        disk_row(x, y + ROW_TOP, chosen, true);
        text(x, y + 259, tr("Check the capacity and connection. Type ERASE in uppercase to continue.",
                             "请核对磁盘容量和接口。确定后，输入大写英文 ERASE。"), 18, ink);
        rect(x, y + 307, 760, 56, 0x1b3041);
        rect(x, y + 361, 760, 2, too_long ? warn : mint);
        text(x + 16, y + 322, too_long ? tr("Invalid input. Press Backspace to clear.",
             "输入无效，请按退格键清空。") : used ? confirm : tr("Type ERASE", "输入 ERASE"),
             18, too_long ? warn : used ? ink : dim);
        text(x, y + 405, tr("Enter   Erase and install", "Enter   抹掉磁盘并安装"), 18, warn);
        text(x, y + 455, first_boot ?
             tr("mnOS will start first. Press Esc and U to keep your current boot order.",
                "将优先启动 mnOS。如需保留原启动顺序，请按 Esc 返回后按 U。") :
             tr("UEFI boot order will stay unchanged.", "不会修改 UEFI 启动顺序。"), 18, dim);
        text(x, y + 541, tr("Esc   Cancel without writing", "Esc   取消，不写入磁盘"), 18, mint);
    } else if (stage == 2) {
        text(x, y + 72, tr("Installing mnOS", "正在安装 mnOS"), 28, ink);
        text(x, y + 119, tr("Keep the installation media and target disk connected.",
                             "请保持安装介质和目标磁盘连接。"), 18, dim);
        disk_row(x, y + ROW_TOP, chosen, true);
        draw_progress(x, y);
    } else {
        text(x, y + 72, failed ? tr("Installation stopped", "安装已停止") :
             tr("Installation complete", "安装完成"), 28, failed ? warn : mint);
        text(x, y + 142, message, 18, ink);
        if (!failed) {
            text(x, y + 224, tr("Remove the installation media and restart from the installed disk.",
                                 "移除安装介质，然后从目标磁盘重新启动。"), 18, ink);
            text(x, y + 268, tr("Create your passwords on the first boot.",
                                 "首次启动时请设置账户密码。"), 18, dim);
            text(x, y + 332, boot_recorded ?
                 tr("Verified mnOS as the first UEFI boot entry.", "已核对 mnOS 为 UEFI 第一启动项。") :
                 first_boot ? tr("Boot order unconfirmed. Select the installed disk in the UEFI menu.",
                                 "无法确认启动顺序。请在 UEFI 启动菜单中选择已安装的磁盘。") :
                              tr("Boot order unchanged. Choose the disk from your UEFI menu.",
                                 "启动顺序未修改。请在 UEFI 启动菜单中选择已安装的磁盘。"),
                 18, boot_recorded ? mint : warn);
        }
        text(x, y + 541, tr("R   Restart       Esc   Return to disk selection",
                             "R   重新启动       Esc   返回磁盘选择"), 18, mint);
    }
    draw_pointer();
}
static void *allocate(size_t bytes) {
    void *p = NULL;
    status (*fn)(uint32_t, size_t, void **) = (void *)bs->fn[5];
    return fn(2, bytes, &p) ? NULL : p;
}
static void release(void *p) {
    if (p) {
        status (*fn)(void *) = (void *)bs->fn[6];
        fn(p);
    }
}
static bool raw_read(void *context, uint64_t lba, unsigned n, void *p) {
    if (!n || n > sizeof bounce / 512 || !storage_read(context, lba, n, bounce))
        return false;
    memcpy(p, bounce, (size_t)n * 512);
    return true;
}
static bool raw_write(void *context, uint64_t lba, unsigned n, const void *p) {
    if (!n || n > sizeof bounce / 512)
        return false;
    memcpy(bounce, p, (size_t)n * 512);
    return storage_write(context, lba, n, bounce);
}
static bool flush(void *p) {
    return storage_flush(p);
}
static bool fs_read(void *p, uint64_t block, void *bytes) {
    return block < data_blocks && raw_read(p, data_start + block * 8, 8, bytes);
}
static bool fs_write(void *p, uint64_t block, const void *bytes) {
    return block < data_blocks && raw_write(p, data_start + block * 8, 8, bytes);
}
static void progress(unsigned n) {
    if (n <= percent || n >= 100) return;
    bool announce = n / 10 != percent / 10 || n == 1 || n == 48 || n == 51 || n == 99;
    percent = n;
    if (pixels) {
        draw_progress((int)width / 2 - 380, (int)height / 2 - 290);
        draw_pointer();
    } else if (announce) {
        char line[128] = "INSTALL ";
        decimal(line + 8, percent);
        size_t pos = strlen(line);
        memcpy(line + pos, "%  ", 3);
        const char *label = progress_label(percent);
        memcpy(line + pos + 3, label, strlen(label) + 1);
        log_message(line);
    }
}
static void boot_write_progress(unsigned n) {
    progress(1 + n * 49 / 100);
}
static bool verify_boot_files(const struct target *disk, uint64_t first,
                              const uint8_t *expected, size_t bytes) {
    if (!bytes) return false;
    progress(51);
    /* The synchronous read already filled our aligned buffer. Compare it
     * in place, before any other operation can reuse it. Count only bytes
     * actually read and matched, including the final partial sector. */
    for (size_t at = 0; at < bytes;) {
        size_t len = bytes - at;
        if (len > sizeof bounce) len = sizeof bounce;
        if (!storage_read(disk, first + at / 512, (unsigned)((len + 511) / 512), bounce) ||
            memcmp(bounce, expected + at, len))
            return false;
        at += len;
        progress(51 + (unsigned)((uint64_t)at * 48 / bytes));
    }
    return true;
}
static void discover(void) {
    count = chosen = 0;
    struct disk_boot_plan plan;
    if (!disk_plan_boot((size_t)(system_payload_end - system_payload), &plan))
        return;
    storage.bs = bs;
    storage.image = self;
#ifdef __aarch64__
    storage.arm64 = true;
#endif
    storage.minimum = plan.data_start + MN_MIN_DATA_SECTORS;
    count = (unsigned)storage_list(&storage, targets, sizeof targets / sizeof targets[0]);
    if (count)
        log_message(first_boot ? "UEFI: mnOS first after installation. U keeps boot order." :
                                 "UEFI: keep boot order. U selects mnOS first.");
    log_message(count ? "INSTALLER READY: choose disk; Enter; type ERASE; Enter."
                      : "INSTALLER: no writable supported target disk.");
}
static void install(void) {
    stage = 2;
    percent = 0;
    draw();
    struct target *b = &targets[chosen];
    if (!storage_confirm(&storage, b, bounce)) {
        failed = true;
        stage = 3;
        message = tr("Disk changed or unavailable. No data was written. Press Esc to rescan.",
                     "磁盘已更换或无法读取。未写入数据。请按 Esc 重新检测。");
        log_message("INSTALL STOP: disk changed or unavailable. No disk writes.");
        draw();
        return;
    }
    uint8_t uuid[16];
    struct rng {
        void *info;
        status (*get)(void *, const struct guid *, size_t, uint8_t *);
    } *rng = NULL;
    status (*locate)(const struct guid *, void *, void **) = (void *)bs->fn[37];
    bool ok =
        !locate(&rng_guid, NULL, (void **)&rng) && rng && !rng->get(rng, NULL, sizeof uuid, uuid);
    /* GPT IDs are identifiers, not password entropy. Fall back to a per-disk
     * deterministic ID when firmware lacks RNG; account creation still requires
     * a cryptographic RNG inside the kernel. */
    if (!ok) {
        memcpy(uuid, "MNOS-INSTALL-001", 16);
        uint64_t last = b->sectors - 1;
        memcpy(uuid + 8, &last, 8);
    }
    uuid[7] = (uuid[7] & 15) | 0x40;
    uuid[8] = (uuid[8] & 63) | 0x80;
    struct disk_io raw = {b, b->sectors, raw_read, raw_write, flush};
    progress(1);
    ok = disk_install_boot(&raw, system_payload, (size_t)(system_payload_end - system_payload),
                           storage.arm64, uuid, boot_write_progress);
    struct mnfs fs = {0};
    struct disk_boot_plan plan;
    if(!disk_plan_boot((size_t)(system_payload_end-system_payload),&plan))ok=false;
    data_start=ok?plan.data_start:0;
    data_blocks = ok?(b->sectors - 34 - data_start) / 8:0;
    struct mnfs_io io = {b, data_blocks, fs_read, fs_write, flush, allocate, release};
    if (ok)
        ok = mnfs_format(&fs, &io) == MN_OK;
    if (ok)
        ok = !mnfs_create(&fs, "/system", true) && !mnfs_create(&fs, "/home", true) &&
             !mnfs_create(&fs, "/home/readme.txt", false);
    const char *welcome = "Welcome to mnOS Desktop.\nThis disk boots the original mnOS kernel and "
                          "native desktop.\nFiles, editor, terminal, settings and local accounts "
                          "are integrated.\nYour personal files are in /disk/home/USERNAME.\n";
    if (ok)
        ok = mnfs_write(&fs, "/home/readme.txt", 0, welcome, strlen(welcome)) == MN_OK;
    if (fs.used)
        mnfs_close(&fs);
    uint64_t start = 0, length = 0;
    uint8_t esp_guid[16];
    if (ok)
        ok = flush(b) && disk_data_partition(&raw, &start, &length) && start == data_start &&
             disk_read_installed_esp(&raw, &plan, uuid, esp_guid);
    if (ok)
        ok = verify_boot_files(b, plan.payload_start, system_payload,
                               (size_t)(system_payload_end - system_payload));
    if (ok) {
        struct mnfs check = {0};
        ok = mnfs_mount(&check, &io, false) == MN_OK;
        if (ok)
            mnfs_close(&check);
    }
    /* Never change firmware on cancel, dry-run, failed install, or opt-out. */
    boot_recorded = ok && first_boot &&
        boot_option_first(system->runtime, b, &plan, esp_guid, storage.arm64);
    if (ok)
        log_message(boot_recorded ? "INSTALL BOOT: mnOS first, verified." :
                    first_boot ? "INSTALL BOOT: unconfirmed, select disk from UEFI menu." :
                                 "INSTALL BOOT: order preserved by request.");
    failed = !ok;
    message = ok ? tr("Boot files and storage verified.", "启动文件和文件系统已校验。") :
                   tr("Disk write or verification failed. Do not use this installation.",
                      "磁盘写入或校验失败。请勿使用本次安装的系统。");
    if (ok) percent = 100;
    stage = 3;
    log_message(ok ? "INSTALL PASS: GPT, FAT32 boot payload readback and MNFS mount verified."
                   : "INSTALL FAIL: disk write/readback.");
    draw();
}
static void start_desktop(void) {
    status (*load)(uint8_t, void *, void *, void *, size_t, void **) = (void *)bs->fn[22];
    status (*start)(void *, size_t *, uint16_t **) = (void *)bs->fn[23];
    void *image = NULL;
    if (!installer_keyboard_close() ||
        load(0, self, NULL, (void *)system_payload, system_payload_end - system_payload, &image) ||
        start(image, NULL, NULL)) {
        failed = true;
        stage = 3;
        installer_keyboard_open(bs, self);
        message = tr("Native boot failed. Check firmware and device compatibility.",
                     "自研内核启动失败。请检查固件和设备兼容性。");
        draw();
    }
}
static void restart(void) {
    struct runtime {
        struct header hdr;
        void *fn[14];
    };
    struct runtime *rt = system->runtime;
    void (*reset)(uint32_t, status, size_t, void *) = (void *)rt->fn[10];
    installer_keyboard_close();
    reset(0, 0, 0, NULL);
}
status efi_main(void *image, struct system_table *s) {
    self = image;
    system = s;
    bs = s->services;
    status (*watchdog)(size_t, uint64_t, size_t, uint16_t *) = (void *)bs->fn[29];
    watchdog(0, 0, 0, NULL);
    status (*locate)(const struct guid *, void *, void **) = (void *)bs->fn[37];
    if (!locate(&gop_guid, NULL, (void **)&video) && video && video->mode) {
        unsigned best = video->mode->current, score_best = ~0u;
        for (uint32_t i = 0; i < video->mode->maximum; i++) {
            struct mode_info *m = NULL;
            size_t n = 0;
            if (!video->query(video, i, &n, &m) && m) {
                if (m->format < 2 && m->width >= 1024 && m->width <= 1920 && m->height >= 720 &&
                    m->height <= 1080) {
                    unsigned score = (m->width > 1280 ? m->width - 1280 : 1280 - m->width) +
                                     (m->height > 720 ? m->height - 720 : 720 - m->height);
                    if (score < score_best) {
                        best = i;
                        score_best = score;
                    }
                }
                release(m);
            }
        }
        if (best != video->mode->current)
            video->set(video, best);
        struct mode_info *m = video->mode->info;
        if (m && m->format < 2 && m->width >= 800 && m->height >= 600 && m->pitch >= m->width &&
            m->pitch <= 16384 && (uint64_t)m->pitch * m->height * 4 <= video->mode->size) {
            pixels = (void *)(uintptr_t)video->mode->base;
            width = m->width;
            height = m->height;
            pitch = m->pitch;
            format = m->format;
        }
    }
    const struct guid pointer_guid = {
        0x31878c87, 0x0b75, 0x11d5, {0x9a, 0x4f, 0, 0x90, 0x27, 0x3f, 0xc1, 0x4d}};
    const struct guid absolute_guid = {
        0x8d59d32b, 0xc655, 0x4ae9, {0x9b, 0x15, 0xf2, 0x59, 0x04, 0x99, 0x2a, 0x43}};
    locate(&pointer_guid, NULL, (void **)&mouse);
    locate(&absolute_guid, NULL, (void **)&tablet);
    mouse_x = width / 2;
    mouse_y = height / 2;
    discover();
    if (installer_keyboard_open(bs, self))
        log_message("INSTALLER: VirtIO MMIO keyboard ready.");
    draw();
    status (*stall)(size_t) = (void *)bs->fn[28];
    for (;;) {
        struct key k = {0};
        bool key_ready = s->in && s->in->read && !s->in->read(s->in, &k);
        if (!key_ready) key_ready = installer_keyboard_read(&k);
        bool changed = false, down = mouse_down;
        struct pointer_state relative = {0};
        struct absolute_state absolute = {0};
        if (mouse && !mouse->state(mouse, &relative)) {
            mouse_x += relative.x;
            mouse_y += relative.y;
            down = relative.left != 0;
            changed = true;
        }
        if (tablet && tablet->mode && !tablet->state(tablet, &absolute)) {
            struct absolute_mode *m = tablet->mode;
            if (m->maxx > m->minx && m->maxy > m->miny && absolute.x >= m->minx &&
                absolute.x <= m->maxx && absolute.y >= m->miny && absolute.y <= m->maxy) {
                uint64_t dx = absolute.x - m->minx, dy = absolute.y - m->miny;
                if (dx <= UINT64_MAX / (width ? width : 1) &&
                    dy <= UINT64_MAX / (height ? height : 1)) {
                    mouse_x = (int)(dx * width / (m->maxx - m->minx));
                    mouse_y = (int)(dy * height / (m->maxy - m->miny));
                    down = (absolute.buttons & 1) != 0;
                    changed = true;
                }
            }
        }
        if (changed) {
            if (mouse_x < 0)
                mouse_x = 0;
            if (mouse_y < 0)
                mouse_y = 0;
            if (mouse_x >= (int)width)
                mouse_x = (int)width - 1;
            if (mouse_y >= (int)height)
                mouse_y = (int)height - 1;
            mouse_visible = true;
            int x = (int)width / 2 - 380, y = (int)height / 2 - 290;
            if (down && !mouse_down && stage == 0 && mouse_x >= x && mouse_x < x + 760) {
                int px = mouse_x - x, py = mouse_y - y;
                char action = 0;
                if (py >= ROW_TOP && py < ROW_TOP + ROW_STEP * VISIBLE_ROWS) {
                    unsigned delta = (unsigned)(py - ROW_TOP);
                    unsigned row = first_row() + delta / ROW_STEP;
                    if (row < count && delta % ROW_STEP < ROW_HEIGHT)
                        chosen = row;
                } else if (px >= 524 && py >= 402 && py < 448 && count)
                    action = '\r';
                else if (px >= 632 && py >= 0 && py < 36)
                    action = 'l';
                else if (py >= 462 && py < 504 && count)
                    action = 'u';
                else if (py >= 535 && py < 574 && px < 190)
                    action = 'r';
                else if (py >= 535 && py < 574 && px >= 246 && px < 570)
                    action = 'b';
                if (action) {
                    k = (struct key){0, (uint16_t)action};
                    key_ready = true;
                }
            }
            mouse_down = down;
        }
        if (!key_ready) {
            if (changed)
                draw();
            stall(10000);
            continue;
        }
        char c = k.unicode < 128 ? (char)k.unicode : 0;
        if (stage == 0) {
            if (k.scan == 1 && chosen)
                chosen--;
            else if (k.scan == 2 && chosen + 1 < count)
                chosen++;
            else if (c == 'l' || c == 'L') {
                chinese = !chinese;
                log_message(chinese ? "INSTALL LANGUAGE zh-CN" : "INSTALL LANGUAGE en");
            } else if ((c == 'u' || c == 'U') && count) {
                first_boot = !first_boot;
                log_message(first_boot ? "UEFI: mnOS first after installation." :
                                         "UEFI: keep boot order.");
            } else if (c == 'r' || c == 'R')
                discover();
            else if (c == 'b' || c == 'B')
                start_desktop();
            else if (c == '\r' && count) {
                stage = 1;
                too_long = false;
                used = 0;
                confirm[0] = 0;
                char target[100];
                disk_label(target, chosen);
                log_message(target);
                log_message(first_boot ? "UEFI: mnOS first. Esc then U to keep boot order." :
                                         "UEFI: boot order will not change.");
                log_message("INSTALL CONFIRM: type ERASE then Enter. Esc cancels without writing.");
            }
        } else if (stage == 1) {
            if (k.scan == 23 || c == 27) {
                stage = 0;
                used = 0;
                log_message("INSTALL CANCELLED: no disk writes.");
            } else if (c == '\b') {
                if (too_long) {
                    too_long = false;
                    used = 0;
                    confirm[0] = 0;
                } else if (used)
                    confirm[--used] = 0;
            } else if (c == '\r') {
                if (!too_long && used == 5 && !memcmp(confirm, "ERASE", 5))
                    install();
                else
                    log_message("INSTALL REFUSED: confirmation must match exactly.");
            } else if (k.unicode >= 32) {
                if (used == 5 || k.unicode >= 127)
                    too_long = true;
                else if (!too_long) {
                    confirm[used++] = c;
                    confirm[used] = 0;
                }
            }
        } else if (stage == 3) {
            if (c == 'r' || c == 'R')
                restart();
            else if (k.scan == 23 || c == 27) {
                stage = 0;
                discover();
            }
        }
        draw();
    }
}
