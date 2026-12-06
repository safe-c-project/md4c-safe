/* What happens: a pointer cast inside an __unsafe { } block is still refused
 * by the ownership pass ("pointer conversion ... has no ownership rule");
 * only an __unsafe function silences it.
 * Expected: an __unsafe block covers its own casts, like an __unsafe function.
 * Sites: md4c.c md_block_in, md_lines_at, md_find_char, pivot cast, detail casts. */
typedef struct { int a; } A;
A* f(char* __bidi_indexable p) { A* r; __unsafe { r = (A*) p; } return r; }
