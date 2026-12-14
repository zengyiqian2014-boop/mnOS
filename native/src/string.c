/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "kernel.h"

/* The kernel can't borrow userspace SIMD state. Move complete words using
 * integer registers, then handle the exact tail without touching more bytes.
 * Explicit aliasing permits copying arbitrary object representations. */
#ifdef __x86_64__
typedef uint64_t memory_word __attribute__((__may_alias__, __aligned__(1)));
#else
typedef uint64_t memory_word __attribute__((__may_alias__));
#endif
#define WORD_MASK (_Alignof(memory_word) - 1u)

int abs(int n) {return n<0?-n:n;}
char *strchr(const char *s,int c) {do {if(*s==(char)c)return (char *)s;}while(*s++);return NULL;}
long labs(long n) {return n<0?-n:n;}
void *memmove(void *dst,const void *src,size_t n) {
    uint8_t *d=dst;const uint8_t *s=src;
    if((uintptr_t)d<(uintptr_t)s)for(size_t i=0;i<n;++i)d[i]=s[i];
    else while(n) {--n;d[n]=s[n];}return dst;
}
void *memset(void *dst, int c, size_t n) {
    uint8_t *d = dst;
    if (n >= sizeof(memory_word)) {
        memory_word fill = (uint8_t)c * UINT64_C(0x0101010101010101);
        while ((uintptr_t)d & WORD_MASK) {
            *d++ = (uint8_t)c;
            --n;
        }
        while (n >= sizeof(memory_word)) {
            *(memory_word *)d = fill;
            d += sizeof(memory_word);
            n -= sizeof(memory_word);
        }
    }
    while (n--)
        *d++ = (uint8_t)c;
    return dst;
}
void *memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = dst;
    const uint8_t *s = src;
    /* On strict-alignment targets a byte prefix can align both pointers
     * only if their initial offsets agree. Otherwise use the byte path. */
    if (n >= sizeof(memory_word) && !(((uintptr_t)d ^ (uintptr_t)s) & WORD_MASK)) {
        while ((uintptr_t)d & WORD_MASK) {
            *d++ = *s++;
            --n;
        }
        while (n >= sizeof(memory_word)) {
            *(memory_word *)d = *(const memory_word *)s;
            d += sizeof(memory_word);
            s += sizeof(memory_word);
            n -= sizeof(memory_word);
        }
    }
    while (n--)
        *d++ = *s++;
    return dst;
}
int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *x = a, *y = b;
    while (n--) {
        if (*x != *y)
            return *x - *y;
        ++x;
        ++y;
    }
    return 0;
}
size_t strlen(const char *s) {
    size_t n = 0;
    while (s[n])
        ++n;
    return n;
}
int strncmp(const char *a, const char *b, size_t n) {
    while (n--) {
        unsigned char x = (unsigned char)*a++, y = (unsigned char)*b++;
        if (x != y) return x < y ? -1 : 1;
        if (!x) return 0;
    }
    return 0;
}
bool streq(const char *a, const char *b) {
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}
int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { ++a; ++b; }
    return (unsigned char)*a - (unsigned char)*b;
}
void number(char *s, uint64_t n) {
    char tmp[21];
    unsigned i = 0, j = 0;
    do {
        tmp[i++] = (char)('0' + n % 10);
        n /= 10;
    } while (n);
    while (i)
        s[j++] = tmp[--i];
    s[j] = 0;
}
