/* What happens: at -O1 and above, returning a char buffer cast to a
 * __counted_by(n) struct pointer traps ("Bounds check failed") although
 * the n elements fit; -O0 passes. md4c.c md_verbatim_lines_at() hits it
 * (off=32, n=2, 512-byte buffer), failing 27 md4c tests at -O2.
 * Expected: no trap at any -O level.
 * This standalone shape does NOT reproduce; md4c does: build the safe-c branch
 * at the commit before "check block line bounds by hand" with -O1 and run
 * test/regressions.txt example 42 (two fenced code blocks). */
#include <stdlib.h>
typedef struct { unsigned type : 8; unsigned flags : 8; unsigned data : 16; unsigned n; } BLK;
typedef struct { unsigned beg, end, indent; } VL;
__attribute__((noinline)) __unsafe static VL* __counted_by(n)
lines_at(char* __bidi_indexable bytes, int off, unsigned n)
{
    return (VL* __bidi_indexable) (bytes + off + sizeof(BLK));
}
int main(int argc, char** argv) {
    (void) argv;
    char* _Owned _Nullable p = calloc(512, 1);
    if (!p) return 1;
    unsigned r = 0;
    for (int off = 0; off <= 32 * argc; off += 32)
        r += lines_at(p, off, 2)[1].end;
    free(_Take(p));
    return (int) r;
}
