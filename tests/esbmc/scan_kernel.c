/* ESBMC proof of md_scan_kernel() (src/md4c-scan.h), compiled without run-time
 * checks: given only its precondition off <= end <= n, every read of s stays in
 * [0, n) and of map in [0, 256), and the result r is the first index in
 * [off, end) whose map entry has a bit of mask, or end:
 *   off <= r <= end, no index in [off, r) is marked, r == end or r is marked.
 * s is exactly n bytes and map exactly 256, so any read past them is a
 * violation. The shipped header is included, not copied. Run by
 * tests/safec-esbmc.sh. */
#include <assert.h>
#include <stdlib.h>
#include "../../src/md4c-scan.h"

#ifndef N_MAX
#  define N_MAX 11
#endif

size_t nondet_size(void);
unsigned nondet_unsigned(void);
char nondet_char(void);

int main(void)
{
    size_t n = nondet_size(), off = nondet_size(), end = nondet_size();
    unsigned mask = nondet_unsigned();
    char* s;
    char* map;
    size_t r, i;

    __ESBMC_assume(n <= N_MAX);
    __ESBMC_assume(off <= end && end <= n);
    s = malloc(n);
    map = malloc(256);
    __ESBMC_assume(map != NULL && (n == 0 || s != NULL));
    for(i = 0; i < n; i++)
        s[i] = nondet_char();
    for(i = 0; i < 256; i++)
        map[i] = nondet_char();

    r = md_scan_kernel(s, n, off, end, map, mask);

    assert(off <= r && r <= end);
    for(i = off; i < r; i++)
        assert(!(map[(unsigned char) s[i]] & mask));
    assert(r == end || (map[(unsigned char) s[r]] & mask));
    free(s);
    free(map);
    return 0;
}
