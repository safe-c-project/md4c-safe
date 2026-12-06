#include <stdlib.h>
typedef struct ST { char* _Owned _Nullable __counted_by_or_null(alloc) buf; unsigned alloc; unsigned n; } ST;
typedef struct _View CTX { const char* __counted_by(size) text; unsigned size; ST* st; } CTX;
static int st_grow(ST* s, unsigned n) {
  char* _Owned _Nullable nb = realloc(_Take(s->buf), n);
  if(nb == NULL) return -1;
  _Set(s->buf, s->alloc, nb, n);
  return 0;
}
static int push(CTX* ctx, unsigned off) {
  if(ctx->st->n >= ctx->st->alloc && st_grow(ctx->st, ctx->st->alloc + 16) != 0) return -1;
  if(ctx->st->buf == NULL || off >= ctx->size) return -1;
  ctx->st->buf[ctx->st->n++] = ctx->text[off];
  return 0;
}
int run(const char* __counted_by(n) t, unsigned n) {
  ST st = { NULL, 0, 0 };
  CTX ctx = { t, n, &st };
  int r = push(&ctx, 0);
  free(_Take(st.buf));
  return r;
}
