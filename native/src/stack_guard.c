/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "kernel.h"
#include "auth.h"

/* GCC (AMD64) and ELF Clang load the first word directly. ARM64 PE Clang
 * uses the Windows cookie ABI even though the kernel has no Windows CRT.
 * Give the object its own page so that sealing it cannot freeze other data. */
#ifdef _WIN32
#define GUARD_SYMBOL "__security_cookie"
#else
#define GUARD_SYMBOL "__stack_chk_guard"
#endif
struct guard_page {
    uintptr_t cookie;
    bool seeded, sealed;
    uint8_t padding[PAGE - sizeof(uintptr_t) - 2 * sizeof(bool)];
};
_Static_assert(sizeof(struct guard_page) == PAGE, "one private guard page");
_Static_assert(sizeof(uintptr_t) == 8, "64-bit kernel required");

/* A terminator pattern protects early boot against some accidental string
 * overruns. It is public and is never treated as randomness. */
#define TERMINATOR 0xff0a0d00ULL
_Alignas(PAGE) volatile struct guard_page kernel_guard __asm__(GUARD_SYMBOL) = {
    .cookie = TERMINATOR
};

uintptr_t stack_guard_page(void) {
    return (uintptr_t)&kernel_guard;
}

const char *stack_guard_status(void) {
    if (!kernel_guard.sealed) return "Stack protector: early boot";
    return kernel_guard.seeded ? "Stack protector: randomized, read-only"
                               : "Stack protector: terminator only, read-only (no secure RNG)";
}

/* Called once by the boot CPU after the entropy devices are available,
 * before starting secondary CPUs or tasks. No returning protected frame may
 * span the change. arch_random itself returns before we change the cookie. */
__attribute__((no_stack_protector)) void stack_guard_init(void) {
    if (kernel_guard.sealed) panic("kernel stack guard already sealed");
    uint8_t seed[32], digest[32];
    if (arch_random(seed, sizeof seed)) {
        sha256_digest(seed, sizeof seed, digest);
        uintptr_t sample;
        memcpy(&sample, digest, sizeof sample);
        if (sample != 0 && sample != UINTPTR_MAX && sample != TERMINATOR) {
            kernel_guard.cookie = sample;
            kernel_guard.seeded = true;
        }
        auth_wipe(&sample, sizeof sample);
    }
    auth_wipe(seed, sizeof seed);
    auth_wipe(digest, sizeof digest);
    kernel_guard.sealed = true;
    memory_seal_stack_guard();
    log_write(stack_guard_status());
    log_write("\n");
}

__attribute__((no_stack_protector)) _Noreturn void __stack_chk_fail(void) {
    panic("kernel stack integrity check failed");
}

#ifdef _WIN32
__attribute__((no_stack_protector)) void __security_check_cookie(uintptr_t actual) {
    if (actual != kernel_guard.cookie) __stack_chk_fail();
}
#endif
