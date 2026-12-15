/* SPDX-License-Identifier: GPL-3.0-or-later
 * Unit-test the freestanding PE cookie ABI with a synthetic saved word.
 * The real MMU permissions and compiler references are checked at boot and
 * by kernel_protections.sh. This test does not corrupt any stack frame. */
#include "kernel.h"
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>

extern void __security_check_cookie(uintptr_t);
static unsigned draws, seals;
static bool have_seed;
static jmp_buf stopped;
static const char *expected_panic;

_Noreturn void panic(const char *message) {
    assert(expected_panic && !strcmp(expected_panic, message));
    longjmp(stopped, 1);
}
bool arch_random(uint8_t *p, size_t n) {
    ++draws;
    for (size_t i=0; i<n; ++i) p[i]=(uint8_t)(i+1);
    return have_seed;
}
void memory_seal_stack_guard(void) {
    ++seals;
    assert(stack_guard_page() % PAGE == 0);
}
void log_write(const char *s) {
    assert(!strcmp(s, stack_guard_status()) || !strcmp(s, "\n"));
}
int main(int argc, char **argv) {
    assert(argc == 2);
    have_seed = !strcmp(argv[1], "seeded");
    assert(have_seed || !strcmp(argv[1], "unavailable"));
    assert(strstr(stack_guard_status(), "early boot"));
    stack_guard_init();
    assert(strstr(stack_guard_status(), have_seed ? "randomized" : "terminator only"));
    uintptr_t actual;
    memcpy(&actual, (const void *)stack_guard_page(), sizeof actual);
    __security_check_cookie(actual);
    expected_panic="kernel stack integrity check failed";
    if (!setjmp(stopped)) {
        __security_check_cookie(actual ^ 1);
        assert(0 && "mismatched saved value returned");
    }
    expected_panic="kernel stack guard already sealed";
    if (!setjmp(stopped)) {
        stack_guard_init();
        assert(0 && "second initialization returned");
    }
    assert(draws == 1 && seals == 1);
    __security_check_cookie(actual);
    printf("GUARD PASS %s: valid cookie, mismatch stop and reseed refusal\n", argv[1]);
}
