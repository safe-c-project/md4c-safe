#include <stdlib.h>
typedef struct ST { char* _Owned _Nullable __counted_by_or_null(alloc) buf; unsigned alloc; } ST;
typedef struct _View CTX { const char* __counted_by(size) text; unsigned size; ST* st; } CTX;
static int grow(CTX* ctx, unsigned n) {
  char* _Owned _Nullable nb = realloc(_Take(ctx->st->buf), n);
  if(nb != NULL) { _Set(ctx->st->buf, ctx->st->alloc, nb, n); return 0; }
  return -1;
}
int run(const char* __counted_by(n) t, unsigned n) {
  ST st = { NULL, 0 };
  CTX ctx = { t, n, &st };
  int r = grow(&ctx, 10);
  free(_Take(st.buf));
  return r;
}
