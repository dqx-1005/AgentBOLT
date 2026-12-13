#!/usr/bin/env bash
# Build the three final experiment groups from the original workloads.
#   Baseline : original llvm-bolt.orig, stock ExtTSP
#   Disabled : patched llvm-bolt, --eliminate-redundant-moves off
#   Optimized: patched llvm-bolt, --eliminate-redundant-moves on
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BINDIR="$ROOT/build/llvm/bin"
[[ -x "$BINDIR/llvm-bolt" ]] || BINDIR="$ROOT/bin"
BASE_BOLT="$BINDIR/llvm-bolt.orig"
PATCHED_BOLT="$BINDIR/llvm-bolt"
[[ -x "$BASE_BOLT" && -x "$PATCHED_BOLT" ]] || {
  echo "missing llvm-bolt or llvm-bolt.orig" >&2; exit 1; }

declare -A ORIG=(
  [redundant_move]="$ROOT/build/bench_redundant_move"
  [detokenizer]="$ROOT/build/bench_detokenizer"
  [compute]="$ROOT/build/bench/bench_compute"
)
declare -A PROFILE=(
  [redundant_move]="$ROOT/profiles/final/redundant_move.fdata"
  [detokenizer]="$ROOT/profiles/final/detokenizer.fdata"
  [compute]="$ROOT/profiles/compute.fdata"
)
COMMON=(-reorder-blocks=ext-tsp -reorder-functions=hfsort
        -split-functions -icf=1 -align-functions=64 -align-blocks=0)

for wl in redundant_move detokenizer compute; do
  out="$ROOT/build/final/$wl"
  mkdir -p "$out" "$ROOT/logs/final"
  for group in Baseline Disabled Optimized; do
    case "$group" in
      Baseline)  bolt="$BASE_BOLT";    extra=() ;;
      Disabled)  bolt="$PATCHED_BOLT"; extra=() ;;
      Optimized) bolt="$PATCHED_BOLT"; extra=(--eliminate-redundant-moves) ;;
    esac
    echo "=== $wl $group"
    "$bolt" "${ORIG[$wl]}" -o "$out/$group" \
        -data="${PROFILE[$wl]}" "${COMMON[@]}" "${extra[@]}" \
        > "$ROOT/logs/final/${wl}_${group}.log" 2>&1
  done
done
