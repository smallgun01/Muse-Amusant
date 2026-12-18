/* Host shim for the v1 caption regression on compilers whose libc lacks strlcpy (MinGW). */
#pragma once
#include <string.h>
#ifndef __GLIBC__
static inline size_t strlcpy(char *dst, const char *src, size_t cap)
{
    size_t n = strlen(src);
    if (cap) {
        size_t c = n < cap - 1 ? n : cap - 1;
        memcpy(dst, src, c);
        dst[c] = '\0';
    }
    return n;
}
#endif
