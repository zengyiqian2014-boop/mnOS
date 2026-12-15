/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "auth.h"
#include <assert.h>
#include <openssl/evp.h>
#include <stdio.h>
#include <string.h>

/* The oracle is a host-only test dependency. Compare both the old contiguous
 * API and the incremental console API with an independent implementation. */
static void compare(size_t len, unsigned rounds) {
    static char input[1024*1024+1];
    static const uint8_t salt[16] = {1,2,3,4,9,0,0,1,7,9,255,42,1,8,4,2};
    uint8_t oracle[32], key[64];
    struct password_kdf plain, streamed;
    struct sha256 prefix = {0};
    assert(len < sizeof input);
    for (size_t i=0; i<len; ++i) input[i] = (char)(' ' + i%95);
    input[len] = 0;
    assert(PKCS5_PBKDF2_HMAC(input, (int)len, salt, sizeof salt, (int)rounds,
                             EVP_sha256(), sizeof oracle, oracle) == 1);
    size_t offset = 0;
    while (len - offset > 256) {
        password_absorb(&prefix, input+offset);
        password_absorb(&prefix, input+offset+64);
        offset += 128;
        for (size_t b=0; b<sizeof prefix.block; ++b) assert(!prefix.block[b]);
    }
    password_key(&prefix, input+offset, len-offset, key);
    for (size_t i=0; i<sizeof prefix; ++i) assert(!((const uint8_t *)&prefix)[i]);
    password_begin_key(&streamed, key, salt, rounds);
    password_begin(&plain, input, salt, rounds);
    assert(password_step(&streamed, 0) == (rounds == 1));
    assert(streamed.done == 1);
    while (!password_step(&streamed, 1024)) {}
    while (!password_step(&plain, 73)) {}
    assert(streamed.done == rounds && plain.done == rounds);
    assert(!memcmp(streamed.result, oracle, sizeof oracle));
    assert(!memcmp(plain.result, oracle, sizeof oracle));
}
int main(void) {
    const size_t lengths[] = {0,1,12,55,56,63,64,65,127,128,129,255,256,257,
                              311,312,319,320,321,4096,1024*1024};
    for (size_t i=0; i<sizeof lengths/sizeof lengths[0]; ++i) {
        compare(lengths[i], 1);
        compare(lengths[i], 1026);
    }
    compare(513, AUTH_ROUNDS);
    puts("PASSWORD PASS: OpenSSL PBKDF2 oracle, 1 byte through 1 MiB, 600000 rounds and incremental budgets");
}
