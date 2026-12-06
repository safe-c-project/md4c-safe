#include <stdlib.h>
typedef struct M { int beg; } M;
typedef struct C { M* _Owned __counted_by(alloc) marks; int alloc; int n; } C;
static M* _Nullable add(C* c) {
  if(c->n >= c->alloc) {
    int na = c->alloc * 2;
    M* _Owned _Nullable nm = realloc(_Take(c->marks), na * sizeof(M));
    if(nm == NULL) return NULL;
    _Set(c->marks, c->alloc, nm, na);
  }
  return &c->marks[c->n++];
}
int run(void) {
  M* _Owned _Nullable m0 = calloc(4, sizeof(M));
  if(m0 == NULL) return -1;
  C c = { m0, 4, 0 };
  M* _Nullable m = add(&c);
  int r = m ? 0 : -1;
  if(m) m->beg = 1;
  int v = c.marks[0].beg; free(_Take(c.marks));
  return r + v;
}
