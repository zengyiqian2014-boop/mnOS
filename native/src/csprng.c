/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "csprng.h"
#include "entropy.h"
#include "../vendor/monocypher/monocypher.h"
#include <string.h>
bool csprng_seed(struct csprng *r,const uint8_t seed[32]) {
    bool valid=entropy_sample_valid(seed,32);
    uint8_t copy[32];memcpy(copy,seed,32);crypto_wipe(r,sizeof *r);
    if(valid){memcpy(r->key,copy,32);r->ready=true;}
    crypto_wipe(copy,sizeof copy);return r->ready;
}
/* Retry the whole request with each trusted provider. A device may already
 * have written part of its result when it reports an error. Small requests
 * still sample a whole word so valid single-byte zeroes are not filtered. */
bool entropy_read(uint8_t *out, size_t n, entropy_reader first, entropy_reader second,
                  entropy_reader third) {
    if (!n) return true;
    if (!out) return false;
    uint8_t word[8];
    const entropy_reader providers[] = {first, second, third};
    uint8_t *sample = n < sizeof word ? word : out;
    size_t bytes = n < sizeof word ? sizeof word : n;
    for (unsigned i = 0; i < 3; ++i) {
        if (!providers[i]) continue;
        crypto_wipe(sample, bytes);
        if (providers[i](sample, bytes) && entropy_sample_valid(sample, bytes)) {
            if (sample == word) {
                memcpy(out, word, n);
                crypto_wipe(word, sizeof word);
            }
            return true;
        }
    }
    crypto_wipe(out, n);
    crypto_wipe(word, sizeof word);
    return false;
}
bool csprng_read(struct csprng *r,uint8_t *out,size_t n) {
    if(!r->ready){crypto_wipe(out,n);return false;}
    const uint8_t nonce[8]={0};uint8_t block[64];
    while(n) {
        /* Half of each ChaCha20 block replaces the key and is never returned.
         * Old state is erased; a later state disclosure cannot recover earlier
         * output. This expands a real seed; it does not manufacture entropy. */
        crypto_chacha20_djb(block,NULL,64,r->key,nonce,0);
        memcpy(r->key,block,32);size_t take=n<32?n:32;
        memcpy(out,block+32,take);out+=take;n-=take;
        crypto_wipe(block,sizeof block);
    }
    return true;
}
