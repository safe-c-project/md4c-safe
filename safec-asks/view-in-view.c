/* md4c site: src/md4c.h MD_BLOCK_CODE_DETAIL holds two MD_ATTRIBUTE (a _View).
 * Happens: any struct field of _View type is refused, even when the outer struct is a _View too:
 *   error: a '_View' lives only in locals and parameters; keep its fields here as owners or indexes
 * Expected: a _View may contain _Views (a struct of borrows made of structs of borrows), since
 * the outer one is also kept only in locals and parameters.
 * Cmd: clang -fsafe-c -c view-in-view.c -o /dev/null */
struct _View A { const char *p; };
struct _View B { struct A a; int x; };
int f(struct B b) { return b.x; }
