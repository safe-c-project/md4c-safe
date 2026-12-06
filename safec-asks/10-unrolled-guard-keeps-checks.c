/* The usual unrolled scan guards four reads with one test (off + 3 < n), but
 * -fsafe-c -O2 keeps a bounds check on each of data[off+1..3]: the 32-bit
 * off + k is not known not to wrap, so off + 3 < n does not imply off + 1 < n
 * to the optimizer. Rewriting with size_t and an end4 = n - 3 bound left the
 * checks too (and added signed compares and a null test per element). md4c
 * moved this loop into an ESBMC-proved _No_bounds_checks kernel instead.
 * clang -fsafe-c -O2 -S 10-unrolled-guard-keeps-checks.c ; count the traps in scan. */
#include <stddef.h>
typedef unsigned MD_SIZE;
MD_SIZE scan(const char* __counted_by(n) data, MD_SIZE n, const char* __counted_by(256) map)
{
    MD_SIZE off = 0;
    while (off + 3 < n && !map[(unsigned char)data[off]] && !map[(unsigned char)data[off + 1]]
                       && !map[(unsigned char)data[off + 2]] && !map[(unsigned char)data[off + 3]])
        off += 4;
    while (off < n && !map[(unsigned char)data[off]])
        off++;
    return off;
}
