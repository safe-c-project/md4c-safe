/* A pointer to an array stored inline in a struct is treated like a pointer
 * into memory the struct owns: a call that takes the struct mutably "may move
 * or free" it. An inline array cannot move while the struct does not, so this
 * is a false positive; md4c-html.c had to re-read r->escape_map in the loop.
 * clang -fsafe-c -c 09-inline-array-field-borrow-ends-at-call.c
 * expected: no error.  actual: 'map' is used after the call to 'emit'. */
#include <stddef.h>
struct R { void (*_Nullable out)(int); char map[256]; };
static void emit(struct R* r, int c) { if (r->out) r->out(c); }
int count(struct R* r, const unsigned char* __counted_by(n) s, size_t n)
{
    const char* map = r->map;
    int k = 0;
    for (size_t i = 0; i < n; i++) {
        if (map[s[i]]) { emit(r, s[i]); k++; }
    }
    return k;
}
