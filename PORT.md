# md4c in Safe C

md4c (CommonMark parser, upstream f9e5eb2 on branch `main`) ported to Safe C
(`clang -fsafe-c`). Every source file of the library and of md2html compiles
under `-fsafe-c` with 0 errors, so out-of-bounds reads, use-after-free and
leaks in the parser are compile errors or run-time traps instead of silent
memory corruption. A plain build is unchanged in API and ABI: the
annotations in `md4c.h` are empty macros unless `__SAFE_C__` is defined.

Gate: `tests/safec-gate.sh [clang]` (includes the ESBMC proofs,
`tests/safec-esbmc.sh`). Compiler: Safe C clang at safe-c main 567d712
(build.snap-main3).

## Measurements (before porting)

| file | lines |
|---|---|
| src/md4c.c | 7464 |
| src/entity.c (generated entity table, ~2100 of it data) | 2186 |
| src/md4c-html.c | 658 |
| src/md4c.h, md4c-html.h, entity.h | 606 |
| md2html/md2html.c, cmdline.c, cmdline.h | 824 |
| total | 11738 |

Survey compile, `-fsafe-c -ferror-limit=0`, errors per file:
md4c.c 1070, md4c-html.c 58, cmdline.c 60, md2html.c 22, entity.c 6.

Grouped (md4c.c): 793 subscripts on unbounded pointers, 74 pointer
arithmetic on unbounded pointers, 32 nullable to nonnull, 20 type-punning
casts (the block byte stream), 19 reads of unions holding pointers, the rest
ownership of the growable buffers. md4c-html.c: 24 casts of the callback
`void*` details, 19 subscripts. cmdline.c: 32 subscripts on argv/option
tables.

## Result

| | |
|---|---|
| files checked | 5 of 5 .c (+ 3 headers) |
| Safe C errors left | 0 |
| trap warnings (single-to-indexable, single-to-count) | 0 |
| lines changed vs upstream | +1889 / -1272 (about 27% of 11738; src/safec.h, the compiler's copy, not counted) |
| `__unsafe` sites | 22 (md4c.c 9, md4c-html.c 8, md4c-scan.h 1, md2html.c 4), 131 lines (1.0% of 12750) |
| unchecked kernels (`_No_bounds_checks`) | 1 (md_scan_kernel, 14 lines), proved with ESBMC |
| tests | prog-tests, all 18 spec/extension/regression suites, pathological: same results as upstream |
| md2html output | byte-identical to upstream on 20 inputs x 2 flag sets |
| speed (50 MB corpus, best of 9, cycles) | port plain 0.99x, port -fsafe-c 0.88x of upstream |

## Design

- `MD_CTX` keeps the input as `_Static __counted_by(size)` (set once by an
  `__unsafe` setter, md_set_text) and owns every growable buffer as
  `_Owned _Nullable __counted_by_or_null(alloc)`, grown with
  `realloc(_Take(...))` + `_Set`.
- Marks, containers, opener stacks and footnote order are used by index.
  A pointer into `MARKS[]` is re-derived after any call that takes a mutable
  ctx (the array may move), which is what the ownership pass checks.
- Block bytes stay a heterogeneous byte stream (MD_BLOCK followed by its
  lines) addressed by byte offsets; the only casts are in five small
  `__unsafe` functions (md_block_in, md_line_in, md_verbatim_line_in,
  md_lines_at, md_verbatim_lines_at). The casts' own checks hold the result
  to the bytes' bounds.
- Label tables (link reference and footnote definitions) are pointer-free:
  definitions in one owned array, CSR buckets of indices, multi-line labels
  and titles merged into one owned string pool referenced by offset.
- Detail structs passed to callbacks as `void*` go through typed one-line
  `__unsafe` helpers (md_detail_a etc.); md4c.h promises the callback reads
  them as the struct of the block or span type.
- `MD_ATTRIBUTE` substring arrays carry no count in the API (it is implicit),
  so they are `_Unchecked`; md4c-html.c reads them in four `__unsafe`
  helpers that recover the count from the terminating offset.
- Tables of string addresses (FOLD_MAP_LIST, HTML tag map) became switches.

## Speed

md2html on a 50 MB corpus (test/*.txt, README.md, CHANGELOG.md repeated),
default flags, best of 9 interleaved hyperfine rounds, same clang
(build.snap-main3; plain = without `-fsafe-c`), -O2. Ratio by CPU cycles,
the steadier number on a loaded machine:

| build | wall ms | cycles | instructions | vs upstream (cycles) |
|---|---|---|---|---|
| upstream plain | 162.9 | 592M | 2691M | 1.00 |
| port plain | 164.9 | 599M | 2738M | 0.99 |
| port -fsafe-c | 185.3 | 672M | 3272M | 0.88 |

Round 1 was 0.79 (0.81 by cycles on the same machine). What moved it:

- The two hottest loops, md_collect_marks' scan for mark characters and
  render_html_escaped's scan for characters to escape, are one shared kernel,
  md_scan_kernel() in src/md4c-scan.h (`__unsafe _No_bounds_checks`, 14
  lines). md_scan() tests its one precondition (off <= end <= n) in checked
  code. Checked rewrites first: size_t or 32-bit indices with an `end4 = n -
  3` bound both left a check on each of the four unrolled reads (repro
  safec-asks/10-unrolled-guard-keeps-checks.c).
- md_free_attribute() called free(NULL) six times per leaf block; it now
  skips empty builds (this also brought port plain from 0.95 to 0.99).
- The growth paths of md_add_mark() and md2html's membuf_append() are
  noinline functions: Safe C's realloc (malloc_size + realloc + bzero of the
  tail) made md_add_mark too big to inline into the scanners.

Where the remaining 12% is: linking the -fsafe-c parser with the plain
renderer gives 0.96, so about a third is in md4c.c and two thirds in
md4c-html.c and md2html.c. The profile has no single hot spot left: each
callback pays a few compares (userdata, function pointer, slice bounds) and
the time is spread over render_html_escaped's callers, process_output, the
callbacks and md_analyze_marks, each 1 to 2%. `__bzero` from the zeroing
realloc is 1.4%. The 0.97 target is not met.

## ESBMC proofs

`tests/safec-esbmc.sh` (run by the gate; SAFEC_NO_ESBMC=1 skips it and says
so). ESBMC 8.5.0, default bounds and pointer checks plus `--overflow-check
--memory-leak-check`, unwinding assertions on.

| kernel | harness | bounds | proof | planted bug (`end - off >= 3`) |
|---|---|---|---|---|
| md_scan_kernel | tests/esbmc/scan_kernel.c | n <= 11, any off <= end <= n, any bytes, any 256-entry map, any mask | SUCCESSFUL, 32 s | FAILED as it must, 40 s |

The harness includes the shipped header, gives s exactly n bytes and map
exactly 256, and checks the result too: off <= r <= end, nothing in [off, r)
marked, r == end or s[r] marked. The bound n <= 11 covers two passes of the
unrolled loop plus every remainder.

## Compiler asks (repros in safec-asks/)

1. FIXED in 567d712 (#87), workaround removed in round 2. **Accepted program traps at run time: `_Take()` drops the count.**
   `_Take(s->p)` of a `__counted_by` field returns a 1-element pointer and
   zeroes the field's count, with no diagnostic; the first access past
   element 0 traps. `_Set(f, n, _Take(local), N)` passes the trap-warning
   flags in md4c.c, though a standalone file warns. Workaround in md4c.c:
   md_rebound_chars / md_rebound_lines (`__unsafe` forge with the count read
   before the take). Repros 00-take-drops-count.c, 00b-take-rebound-workaround.c.
2. FIXED in 567d712 (#86: pointer differences were divided with `exact`), hand check removed in round 2. **False run-time trap at -O1 and above** on casting a `__bidi_indexable`
   char buffer to `MD_VERBATIMLINE* __counted_by(n)` in md_verbatim_lines_at:
   values are in bounds (off 32, n 2, 512-byte buffer; a hand check with the
   same values passes), -O0 passes. 27 md4c tests failed. The standalone
   repro 01-o1-cast-check-false-trap.c does not reproduce; md4c at the
   commit before "check block line bounds by hand" does.
3. **`__unsafe { }` blocks are still ownership-checked**: a cast inside one
   is refused; only an `__unsafe` function works. Repro
   05-unsafe-block-still-ownership-checked.c. Cost: about 12 one-line
   helper functions.
4. **`_View` false positive**: changing an owner through `ctx->field` while a
   `_View` holds text reports "'text' is left in 'ctx' after '_Take'".
   Repros 01-view-take-through-pointer.c, 02-view-owner-change-ends-unrelated-borrow.c.
5. **Growable owned fields must be `_Nullable`** to be grown with `_Take`,
   so every read needs a NULL check (md_marks/md_containers accessors).
   Repro 03-growable-owner-field-must-be-nullable.c.
6. **`_View` cannot nest and cannot hold `_Unchecked` pointers**, so the
   public detail structs could not be views. Repros view-in-view.c,
   unchecked-in-view.c.
7. **Pointer-to-pointer cursor parameters**: `MD_MARK**` out-parameters
   need `__single` locals; md4c switched to indices. Repro
   06-pointer-to-pointer-param.c.
8. Static tables of string addresses failed in ClangIR in md4c.c (not
   reduced to a standalone repro).

9. **Pointer to an inline array field ends at a call**: `const char* map =
   r->map;` (an array inside the struct) is refused after a call that takes
   `r` mutably, though the array cannot move. Repro
   09-inline-array-field-borrow-ends-at-call.c.
10. **Unrolled guard keeps per-element checks**: `off + 3 < n` does not let
    the optimizer drop the checks on `data[off+1..3]` (32-bit index, or
    size_t with an `n - 3` bound). Repro 10-unrolled-guard-keeps-checks.c.
11. **Allocation zeroing cost** (a question, not a bug): malloc becomes
    calloc and realloc zeroes the grown tail; 1.4% of md2html, and it made
    md_add_mark too big to inline. Repro 11-alloc-zeroing-cost.c.

## Upstream bugs found

- md_add_mark, md_push_container, md_push_block_bytes update the alloc size
  before realloc, so after a failed realloc the size is larger than the
  buffer. Latent only: every caller aborts the parse on that failure. The
  port sets size and pointer together with `_Set` after success.
- md_setup_fenced_code_detail reads the fence line through `(block + 1)`
  with no count; safe only by md_analyze_line's invariant that a fenced
  block keeps its opening fence as line 0.

## Left

- Speed: -fsafe-c is 0.88x; the rest is spread over the callbacks (see Speed).
- Fuzzing: not run. The frozen compiler build has no compiler-rt
  (no libclang_rt.fuzzer), so test/fuzzers cannot link with it.
- Leak on realloc failure of a moved-out buffer (`realloc(_Take(x))`
  failing loses x); OOM only.
