/* What happens: _Take() of a __counted_by_or_null owned field into a plain
 * local gives the local 1-element bounds. The program compiles with no
 * diagnostic and traps at run time on the first access past element 0
 * ("Pointer above bounds"). md4c's block bytes, pool, footnote lines and
 * temp buffer all hit this (md4c.c md_process_all_blocks etc.).
 * Expected: the local inherits the field's count (as a plain read of the
 * field does), or a compile error saying the bound is lost.
 * Run: clang -fsafe-c take.c && ./a.out  -> panics. */
#include <stdlib.h>
struct S { char* _Owned _Nullable __counted_by_or_null(n) p; int n; };
int main(void) {
    struct S s = { 0 };
    char* _Owned _Nullable q = malloc(16);
    if (!q) return 1;
    _Set(s.p, s.n, _Take(q), 16);
    char* _Owned _Nullable t = _Take(s.p);
    int r = 0;
    if (t) { t[4] = 1; r = t[4]; }   /* traps: bounds are t..t+1 */
    free(_Take(t));
    return r - 1;
}
