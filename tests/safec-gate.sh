#!/bin/bash
# Safe C gate: every file compiles under -fsafe-c with 0 errors and 0 trap
# warnings, md4c's test suites give the same results as upstream, and md2html
# output on the spec files is byte-identical to upstream's, and the unchecked
# kernels keep their ESBMC proofs (tests/safec-esbmc.sh).
# Usage: tests/safec-gate.sh [clang]   (upstream = branch main of this repo)
set -euo pipefail
cd "$(dirname "$0")/.."
# The compiler is a Safe C clang: argument, $CC, or clang on PATH.
CC=${1:-${CC:-clang}}
export SDKROOT=${SDKROOT:-$(xcrun --show-sdk-path 2>/dev/null || true)}
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
FILES="src/md4c.c src/md4c-html.c src/entity.c md2html/md2html.c md2html/cmdline.c"
DEFS="-DMD_VERSION_MAJOR=0 -DMD_VERSION_MINOR=5 -DMD_VERSION_RELEASE=2"
fail=0

# safec.h must stay identical to the compiler's copy.
HDR=$("$CC" -print-resource-dir)/include/safec.h
if [ -f "$HDR" ] && ! cmp -s "$HDR" src/safec.h; then echo "FAIL src/safec.h differs from $HDR"; fail=1; fi

errors=0; traps=0
for f in $FILES; do
    e=$("$CC" -fsafe-c -c -O2 -Isrc $DEFS -ferror-limit=0 -w "$f" -o /dev/null 2>&1 | grep -c 'error:' || true)
    t=$("$CC" -fsafe-c -c -O2 -Isrc $DEFS "$f" -o /dev/null -Wno-everything \
        -Wbounds-attributes-implicit-conversion-single-to-explicit-indexable \
        -Wbounds-safety-single-to-count 2>&1 | grep -c 'warning:' || true)
    printf '%-20s errors %3d  trap warnings %3d\n' "$f" "$e" "$t"
    errors=$((errors + e)); traps=$((traps + t))
done
[ "$errors" -eq 0 ] && [ "$traps" -eq 0 ] || fail=1

mkdir -p "$OUT/up"
git archive main src md2html | tar x -C "$OUT/up"
"$CC" -O2 -Isrc $DEFS $FILES -o "$OUT/md2html-safec" -fsafe-c 2>/dev/null
(cd "$OUT/up" && "$CC" -O2 -Isrc $DEFS $FILES -o "$OUT/md2html-up" 2>/dev/null)

suite() {
    # The scripts exit non-zero on failures; the comparison below decides.
    (set +e; cd test
     python3 prog-tests.py "$1"
     for s in *.txt; do
         [ "$s" = coverage.txt ] && continue
         python3 run-testsuite.py -s "$s" -p "$1"
     done
     python3 pathological-tests.py -p "$1") 2>&1 | grep -E 'passed|failed|^OK|FAILED|errored|^Testing|^Ran' | sed -E 's/ in [0-9.]+s//' || true
}
suite "$OUT/md2html-up" > "$OUT/suite-up.txt"
suite "$OUT/md2html-safec" > "$OUT/suite-safec.txt"
if cmp -s "$OUT/suite-up.txt" "$OUT/suite-safec.txt"; then
    echo "test suites: same as upstream ($(grep -ci passed "$OUT/suite-safec.txt") result lines)"
    grep -E '[0-9]+ passed' "$OUT/suite-safec.txt" | head -3
else
    echo "FAIL test suites differ from upstream"; diff "$OUT/suite-up.txt" "$OUT/suite-safec.txt" | head -20; fail=1
fi

same=0; diffs=0
for s in test/*.txt README.md; do
    for flags in "" "--full-html --ftables --fstrikethrough --ftasklists --fpermissive-autolinks --flatex-math --fwiki-links --funderline --ffootnotes --fspoilers --fhighlight --fsuperscripts --fsubscripts --finsert --fadmonitions"; do
        "$OUT/md2html-up" $flags "$s" > "$OUT/a" 2>&1 || true
        "$OUT/md2html-safec" $flags "$s" > "$OUT/b" 2>&1 || true
        if cmp -s "$OUT/a" "$OUT/b"; then same=$((same + 1)); else diffs=$((diffs + 1)); echo "FAIL output differs: $s $flags"; fi
    done
done
echo "md2html outputs byte-identical: $same, different: $diffs"
[ "$diffs" -eq 0 ] || fail=1

# The kernels compiled without run-time checks must keep their ESBMC proofs.
# SAFEC_NO_ESBMC=1 skips them, and says so.
if [ "${SAFEC_NO_ESBMC:-0}" = 1 ]; then echo "ESBMC proofs: SKIPPED (SAFEC_NO_ESBMC=1)"
elif ! tests/safec-esbmc.sh; then fail=1; fi

unsafe=$(cat src/*.c src/*.h md2html/*.c md2html/*.h | grep -cE '__unsafe' || true)
echo "Safe C errors: $errors  trap warnings: $traps  __unsafe lines: $unsafe"
[ "$fail" -eq 0 ] && echo "GATE PASS" || { echo "GATE FAIL"; exit 1; }
