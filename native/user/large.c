/* SPDX-License-Identifier: GPL-3.0-or-later
 * Multi-page native ABI regression application. No libc or Linux syscall ABI. */
#include "api.h"
static const unsigned char readonly[8193] __attribute__((aligned(4096))) = {
    [0] = 0x13, [4096] = 0x37, [8192] = 0x91
};
static volatile unsigned char initialized[8193] __attribute__((aligned(4096))) = {
    [0] = 0x21, [4096] = 0x43, [8192] = 0x65
};
static volatile unsigned char zeroed[16384] __attribute__((aligned(4096)));
#ifdef PROGRAM_large
static char path[128] __attribute__((aligned(4096)));
#endif
__attribute__((noinline, section(".text.tail")))
static unsigned tail(unsigned value) { return value * 17 + 23; }
static void check(int value) { if (!value) native_exit(112); }
_Noreturn void _start(void) {
    const volatile unsigned char *read = readonly;
    check(read[0] == 0x13 && read[4096] == 0x37 && read[8192] == 0x91);
    check(initialized[0] == 0x21 && initialized[4096] == 0x43 && initialized[8192] == 0x65);
    for (unsigned i = 0; i < sizeof zeroed; ++i) check(!zeroed[i]);
    check(tail(initialized[0]) == 0x21 * 17 + 23);
#ifdef PROGRAM_largefaultro
    static const char warning[] = "LARGE-RO: trying to write later read-only page\n";
    native_write(warning, sizeof warning - 1);
    *(volatile unsigned char *)(uintptr_t)(readonly + 4096) = 1;
    native_exit(113);
#elif defined(PROGRAM_largenx)
    static const char warning[] = "LARGE-NX: trying to execute later data page\n";
    native_write(warning, sizeof warning - 1);
#ifdef __aarch64__
    initialized[4096] = 0xc0; initialized[4097] = 0x03;
    initialized[4098] = 0x5f; initialized[4099] = 0xd6; /* ret */
#else
    initialized[4096] = 0xc3; /* ret */
#endif
    ((void (*)(void))(uintptr_t)&initialized[4096])();
    native_exit(114);
#else
    uint64_t identity = (uint64_t)native_getpid();
    for (unsigned i = 0; i < sizeof zeroed; ++i) zeroed[i] = (unsigned char)(identity + i);
    check(!native_call(5, 3, 0));
    for (unsigned i = 0; i < sizeof zeroed; ++i) check(zeroed[i] == (unsigned char)(identity + i));
    int64_t home = native_file(NATIVE_FILE_HOME, 0, path, sizeof path, 1);
    check(home > 0 && home < 64);
    const char suffix[] = "/large-native.bin";
    for (unsigned i = 0; i < sizeof suffix; ++i) path[home + i] = suffix[i];
    int64_t created = native_file(NATIVE_FILE_CREATE, path, 0, 0, 0);
    check(created == 0 || created == -17);
    if (created == -17) {
        check(native_file(NATIVE_FILE_READ, path, (void *)(uintptr_t)&zeroed[8192], 1, 0) == 1);
        check(zeroed[8192] == 0x43);
        static const char persisted[] = "LARGE: previous boot file present\n";
        native_write(persisted, sizeof persisted - 1);
    }
    check(native_file(NATIVE_FILE_WRITE, path, (void *)(uintptr_t)&initialized[4096], 1, 0) == 1);
    check(native_file(NATIVE_FILE_READ, path, (void *)(uintptr_t)&zeroed[8192], 1, 0) == 1);
    check(zeroed[8192] == 0x43);
    check(native_file(NATIVE_FILE_READ, path, (void *)(uintptr_t)(readonly + 4096), 1, 0) == -14);
    static const char ok[] = "LARGE: multi-page code, read-only data, BSS, scheduling and file I/O passed\n";
    native_write(ok, sizeof ok - 1);
    native_exit(0);
#endif
}
