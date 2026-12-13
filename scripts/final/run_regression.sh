#!/usr/bin/env bash
# Regression check using a prebuilt input, so no compiler is needed at runtime.
set -euo pipefail
ROOT="${1:-$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)}"
BINDIR="$ROOT/bin"
[[ -x "$BINDIR/llvm-bolt" ]] || BINDIR="$ROOT/build/llvm/bin"
BOLT="$BINDIR/llvm-bolt"
OBJDUMP="$BINDIR/llvm-objdump"
FILECHECK="$BINDIR/FileCheck"
TEST="$ROOT/results/final/regression/redundant-moves.test"
EXE="$ROOT/results/final/regression/redundant_moves.exe"
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
"$BOLT" "$EXE" -o "$TMP/test.bolt" --eliminate-redundant-moves > "$TMP/bolt.out" 2>&1
"$OBJDUMP" -d --no-show-raw-insn --disassemble-symbols=positive_path \
  "$TMP/test.bolt" > "$TMP/pos.dis"
"$OBJDUMP" -d --no-show-raw-insn --disassemble-symbols=negative_path \
  "$TMP/test.bolt" > "$TMP/neg.dis"
"$FILECHECK" "$TEST" --check-prefix=CHECK-BOLT < "$TMP/bolt.out"
"$FILECHECK" "$TEST" --check-prefix=POS < "$TMP/pos.dis"
"$FILECHECK" "$TEST" --check-prefix=NEG < "$TMP/neg.dis"
"$OBJDUMP" -d --no-show-raw-insn --disassemble-symbols=move8,move16,move64 \
  "$TMP/test.bolt" > "$TMP/width.dis"
"$FILECHECK" "$TEST" --check-prefix=WIDTH < "$TMP/width.dis"
"$OBJDUMP" -d --no-show-raw-insn --disassemble-symbols=cmov_path \
  "$TMP/test.bolt" > "$TMP/cmov.dis"
"$FILECHECK" "$TEST" --check-prefix=CMOV < "$TMP/cmov.dis"
grep "redundant register moves" "$TMP/bolt.out"
echo "regression: PASS (CHECK-BOLT, POS, NEG, WIDTH, CMOV)"
