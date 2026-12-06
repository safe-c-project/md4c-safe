/* What happens: a T** out-parameter for a cursor into a borrowed array is
 * refused, so md4c's MD_MARK** opener-stack cursors became int indices.
 * Expected: a borrow out-parameter form (or a clear message naming the fix).
 * Sites: md4c.c md_scan_left/right_for_resolved_mark, opener stacks. */
struct M { int x; };
static void next(struct M* __counted_by(n) a, int n, struct M** p) { *p = &a[n - 1]; }
int g(struct M* __counted_by(n) a, int n) { struct M* c; next(a, n, &c); return c->x; }
