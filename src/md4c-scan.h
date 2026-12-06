/*
 * The byte scan shared by md4c.c (mark characters) and md4c-html.c (characters
 * to escape): the hottest loops of the parser and of the renderer.
 *
 * md_scan_kernel() is compiled without run-time bounds checks. Its only
 * precondition is off <= end <= n, which md_scan() tests once in checked code
 * before calling it. tests/esbmc/scan_kernel.c proves with ESBMC that every
 * read is then in bounds (s[0..n), map[0..256)) and that the result is the
 * first index in [off, end) whose map entry has a bit of mask, or end.
 */

#ifndef MD4C_SCAN_H
#define MD4C_SCAN_H

#include <stddef.h>

#include "safec.h"

/* Reads s[off..end) and map[(unsigned char) s[i]] only: the unrolled loop
 * runs while end - off >= 4 (no wrap, as off <= end), so off + 3 < end <= n. */
__unsafe _No_bounds_checks static inline size_t
md_scan_kernel(const char* __counted_by(n) s, size_t n, size_t off, size_t end,
               const char* __counted_by(256) map, unsigned mask)
{
    (void) n;
    while(end - off >= 4  &&  !(map[(unsigned char) s[off+0]] & mask)
                          &&  !(map[(unsigned char) s[off+1]] & mask)
                          &&  !(map[(unsigned char) s[off+2]] & mask)
                          &&  !(map[(unsigned char) s[off+3]] & mask))
        off += 4;
    while(off < end  &&  !(map[(unsigned char) s[off]] & mask))
        off++;
    return off;
}

/* The first index in [off, end) of s whose map entry has a bit of mask set,
 * or end (off itself if off >= end). end past n stops the program. */
static inline size_t
md_scan(const char* __counted_by(n) s, size_t n, size_t off, size_t end,
        const char* __counted_by(256) map, unsigned mask)
{
    if(off >= end)
        return off;
    if(end > n)
        __builtin_trap();
    return md_scan_kernel(s, n, off, end, map, mask);
}

#endif  /* MD4C_SCAN_H */
