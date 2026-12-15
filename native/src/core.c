/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "kernel.h"
#include "boot_layout.h"
#include "usb.h"
struct boot_info boot;
char cpu_brand[49];
bool cpu_smep, cpu_smap;

static bool serial_available;
static void serial_init(void) {
    /* Unmapped ISA ports commonly return all ones, including DATA_READY.
     * Never treat that value as proof of a console. */
    if (inb(0x3fd) == 0xff) return;
    outb(0x3f9, 0);
    outb(0x3fb, 0x80);
    outb(0x3f8, 1);
    outb(0x3f9, 0);
    outb(0x3fb, 3);
    outb(0x3fa, 0xc7);
    outb(0x3fc, 0x0b);
    serial_available = inb(0x3fb) == 3;
}
void serial_poll_input(void) {
    if (!serial_available) return;
    /* Keep a bounded batch so a fast console cannot monopolize a tick. */
    for (unsigned n = 0; n < 64; n++) {
        uint8_t status = inb(0x3fd);
        if (status == 0xff || !(status & 1)) return;
        uint8_t data = inb(0x3f8);
        if (!(status & 0x1c)) /* Discard break, parity and framing errors. */
            ui_serial_key((char)data);
    }
}
void log_write(const char *s) {
    if (!serial_available) return;
    static unsigned lock;
    uint64_t flags;
    __asm__ volatile("pushfq; popq %0; cli" : "=r"(flags) :: "memory");
    while (__atomic_exchange_n(&lock, 1, __ATOMIC_ACQUIRE)) __asm__ volatile("pause");
    while (*s) {
        unsigned wait = 100000;
        while (!(inb(0x3fd) & 0x20) && --wait) {
        }
        outb(0x3f8, (uint8_t)*s++);
    }
    __atomic_store_n(&lock, 0, __ATOMIC_RELEASE);
    if (flags & (1ULL << 9)) __asm__ volatile("sti" ::: "memory");
}
void log_dec(uint64_t n) {
    char b[21];
    number(b, n);
    log_write(b);
}
void log_hex(uint64_t n) {
    char b[19] = "0x";
    for (unsigned i = 0; i < 16; ++i)
        b[i + 2] = "0123456789abcdef"[(n >> (60 - i * 4)) & 15];
    b[18] = 0;
    log_write(b);
}
_Noreturn void panic(const char *s) {
    __asm__ volatile("cli");
    log_write("\nPANIC: ");
    log_write(s);
    log_write("\n");
    ui_panic(s);
    if (boot.selftest)
        outl(0xf4, 0x11);
    for (;;)
        __asm__ volatile("hlt");
}
static bool token(const char *s, const char *wanted) {
    size_t n = strlen(wanted);
    while (*s) {
        while (*s == ' ')
            ++s;
        size_t k = 0;
        while (s[k] && s[k] != ' ')
            ++k;
        if (k == n && !memcmp(s, wanted, n))
            return true;
        s += k;
    }
    return false;
}
static void parse_boot(uintptr_t address) {
    if (address & 7)
        panic("unaligned multiboot structure");
    uint32_t total = *(uint32_t *)address;
    if (total < 16 || total > 1024 * 1024 || address + total >= 0x100000000ULL)
        panic("invalid multiboot extent");
    boot.mb_start = address;
    boot.mb_end = address + total;
    for (uintptr_t p = address + 8; p + 8 <= boot.mb_end;) {
        struct mb_tag *tag = (void *)p;
        if (tag->size < 8 || tag->size > boot.mb_end - p)
            panic("invalid boot tag");
        if (tag->type == 0)
            break;
        if (tag->type == MNOS_SECURE_BOOT_TAG && tag->size == 8)
            boot.secure_boot = true;
        if(tag->type==MNOS_ENTROPY_TAG&&tag->size==MNOS_ENTROPY_TAG_SIZE) {
            uint32_t *fields=(void *)p;
            if(fields[2]==1)rng_firmware_seed((const uint8_t *)(p+16),fields[3]);
            volatile uint8_t *seed=(void *)(p+16);for(unsigned i=0;i<32;i++)seed[i]=0;
        }
        if (tag->type == 1 && tag->size > 8) {
            const char *cmd = (void *)(p + 8);
            bool end = false;
            for (size_t i = 0; i < tag->size - 8; ++i)
                if (!cmd[i]) {
                    end = true;
                    break;
                }
            if (end)
                boot.selftest = token(cmd, "mnos.selftest=1");
        }
        if (tag->type == 6) {
            struct mb_mmap *m = (void *)p;
            if (tag->size < 16 || m->entry_size < sizeof(struct mb_mmap_entry) ||
                (tag->size - 16) % m->entry_size)
                panic("invalid memory map");
            boot.map = m;
        }
        if (tag->type == 8 && tag->size >= 38) {
            struct fb_tag {
                struct mb_tag t;
                uint64_t addr;
                uint32_t pitch, w, h;
                uint8_t bpp, type;
                uint16_t reserved;
                uint8_t rp, rs, gp, gs, bp, bs;
            } __attribute__((packed));
            const struct fb_tag *f = (void *)p;
            if (f->bpp == 32 && f->type == 1 && f->w >= 640 && f->h >= 480 && f->w <= 2560 &&
                f->h <= 1440 && f->pitch >= f->w * 4 && !(f->pitch & 3) &&
                f->addr < 0x100000000ULL && (uint64_t)f->pitch * f->h <= 0x100000000ULL - f->addr &&
                f->rs == 8 && f->gs == 8 && f->bs == 8 && f->rp <= 24 && f->gp <= 24 &&
                f->bp <= 24 && f->rp != f->gp && f->rp != f->bp && f->gp != f->bp) {
                boot.fb = (struct framebuffer){
                    (void *)(uintptr_t)f->addr, f->w, f->h, f->pitch, f->rp, f->gp, f->bp};
            }
        }
        if (tag->type == 14 && tag->size >= 28 && !boot.rsdp)
            boot.rsdp = (void *)(p + 8);
        if (tag->type == 15 && tag->size >= 44)
            boot.rsdp = (void *)(p + 8);
        p += (tag->size + 7ULL) & ~7ULL;
    }
    if (!boot.map)
        panic("bootloader did not supply a memory map");
}
__attribute__((no_stack_protector)) void kernel_main(uintptr_t address) {
    serial_init();
    smp_bootstrap();
    log_write("mnOS native / x86_64\n");
    parse_boot(address);
    uint32_t a, b, c, d;
    cpuid(0x80000000, 0, &a, &b, &c, &d);
    if (a >= 0x80000004)
        for (unsigned i = 0; i < 3; ++i) {
            cpuid(0x80000002 + i, 0, &a, &b, &c, &d);
            memcpy(cpu_brand + i * 16, &a, 4);
            memcpy(cpu_brand + i * 16 + 4, &b, 4);
            memcpy(cpu_brand + i * 16 + 8, &c, 4);
            memcpy(cpu_brand + i * 16 + 12, &d, 4);
        }
    cpu_brand[48] = 0;
    cpuid(0, 0, &a, &b, &c, &d);
    if (a >= 7) {
        cpuid(7, 0, &a, &b, &c, &d);
        cpu_smep = (b & (1u << 7)) != 0;
        cpu_smap = (b & (1u << 20)) != 0;
    }
    memory_init();
    log_write("PASS: physical page allocator / kernel W^X / null and stack guards\n");
    ++test_passed;
    interrupts_init();
    pci_scan();
    stack_guard_init();
    usb_init();
    power_init();
    input_init();
    ui_init();
    files_init();
    smp_prepare();
    tasks_init();
    smp_start();
    log_write("BOOT: entering ring 3; per-CPU preemption (PIT/LAPIC) at 100 Hz\n");
    cr3_set(tasks[0].cr3);
    enter_frame(&tasks[0].frame);
}
