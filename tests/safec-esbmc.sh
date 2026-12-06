#!/bin/bash
# ESBMC proofs of the Safe C kernels (functions marked `__unsafe _No_bounds_checks`,
# compiled without run-time checks). Each harness in tests/esbmc includes the shipped
# source, assumes only the kernel's documented precondition over nondet inputs, and
# must verify with ESBMC's bounds and pointer checks, --overflow-check,
# --memory-leak-check and unwinding assertions (on by default: an unwind bound too
# small for the loops fails the proof).
# Then a self-test: each harness runs again on a copy of src/ with one bound in the
# kernel planted one off; ESBMC must find it, or the harness proves nothing.
# Usage: tests/safec-esbmc.sh      ESBMC=path  ESBMC_TIMEOUT=seconds (default 600)
set -euo pipefail
cd "$(dirname "$0")/.."
ESBMC=${ESBMC:-$HOME/.local/bin/esbmc}
TMO=${ESBMC_TIMEOUT:-600}
SYSROOT=()
if command -v xcrun > /dev/null; then SYSROOT=(--sysroot "$(xcrun --show-sdk-path)"); fi
FLAGS="--overflow-check --memory-leak-check"
fail() { echo "safec-esbmc: FAIL: $*" >&2; exit 1; }
command -v "$ESBMC" > /dev/null || fail "no esbmc at $ESBMC"

# harness | --unwind | file of the planted bug | text | planted text
proofs=(
  "scan_kernel|258|src/md4c-scan.h|while(end - off >= 4|while(end - off >= 3"
)

run() {   # dir harness unwind -> prints the verdict line
  local log=$1/esbmc-$2.log
  ( cd "$1/tests/esbmc" && timeout "$TMO" "$ESBMC" "$2.c" -I ../../src "${SYSROOT[@]}" $FLAGS --unwind "$3" ) > "$log" 2>&1 || true
  grep -E '^VERIFICATION (SUCCESSFUL|FAILED)' "$log" | tail -1 || echo "no verdict (timeout or error), see $log"
}

work=$(mktemp -d "${TMPDIR:-/tmp}/safec-esbmc.XXXXXX")
trap 'rm -rf "$work"' EXIT
for p in "${proofs[@]}"; do
  IFS='|' read -r h unwind file text planted <<< "$p"
  mkdir -p "$work/ok/tests/esbmc" "$work/bug/tests/esbmc"
  cp -R src "$work/ok/"; cp -R src "$work/bug/"
  cp "tests/esbmc/$h.c" "$work/ok/tests/esbmc/"; cp "tests/esbmc/$h.c" "$work/bug/tests/esbmc/"
  t0=$SECONDS
  v=$(run "$work/ok" "$h" "$unwind")
  echo "$h: $v (--unwind $unwind, $((SECONDS - t0)) s)"
  [ "$v" = "VERIFICATION SUCCESSFUL" ] || fail "$h"
  T="$text" P="$planted" perl -0pi -e 'my ($t, $p) = ($ENV{T}, $ENV{P}); s/\Q$t\E/$p/ or die "planted text not found\n"' "$work/bug/$file" \
    || fail "$h: could not plant the bug"
  t0=$SECONDS
  v=$(run "$work/bug" "$h" "$unwind")
  echo "$h, planted bug: $v ($((SECONDS - t0)) s)"
  [ "$v" = "VERIFICATION FAILED" ] || fail "$h: the planted bug was not found"
  rm -rf "$work/ok" "$work/bug"
done
echo "safec-esbmc: PASS"
