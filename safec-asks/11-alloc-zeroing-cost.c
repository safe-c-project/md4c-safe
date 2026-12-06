/* Not a bug, a cost to weigh: under -fsafe-c malloc() becomes calloc() and
 * realloc() becomes malloc_size + realloc + bzero of the grown tail. In md2html
 * (output buffer grown by 1.5x) __bzero is about 1.4% of the run, and the
 * growth path is large enough that md_add_mark() stopped inlining until its
 * growth was moved to a noinline function. Ask: could realloc of a buffer whose
 * count tracks the initialized prefix (n_used separate from alloc) skip the
 * zeroing, or could the zeroing be an out-of-line runtime call?
 * clang -fsafe-c -O2 -S 11-alloc-zeroing-cost.c ; see malloc_size, bzero in grow. */
#include <stdlib.h>
#include "safec.h"
struct buf { size_t alloc; char* _Owned _Nullable __counted_by_or_null(alloc) p; };
int grow(struct buf* b, size_t n)
{
    size_t old = b->alloc;
    char* _Owned _Nullable q = realloc(_Take(b->p), n);
    if (q == NULL) return -1;
    (void) old;
    _Set(b->p, b->alloc, q, n);
    return 0;
}
