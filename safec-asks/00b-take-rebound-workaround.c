#include <stdlib.h>
#include <ptrcheck.h>
struct S { char* _Owned _Nullable __counted_by_or_null(n) p; int n; };
__unsafe static char* _Owned _Nullable __counted_by_or_null(n)
rebound(char* _Owned _Nullable p, int n)
{
    return __unsafe_forge_bidi_indexable(char*, p, n);
}
int main(void) {
    struct S s = { 0 };
    char* _Owned _Nullable q = malloc(16);
    if (!q) return 1;
    _Set(s.p, s.n, _Take(q), 16);
    int old = s.n;
    int n = 0;
    char* _Owned _Nullable __counted_by_or_null(n) t = NULL;
    _Set(t, n, rebound(_Take(s.p), old), old);
    int r = 0;
    if (t) { t[4] = 1; r = t[4]; }
    _Set(s.p, s.n, t, old);
    free(_Take(s.p));
    return r - 1;
}
