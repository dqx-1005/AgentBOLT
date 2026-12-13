#!/usr/bin/env bash
# Final experiment entry point.
#   RUN_FULL=0  skip the 20-round timing run (smoke + regression only)
#   CPU=2       CPU for taskset; PERF=0 disables perf stat
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT"

BINDIR="$ROOT/bin"
[[ -x "$BINDIR/llvm-bolt" ]] || BINDIR="$ROOT/build/llvm/bin"
echo "== binaries =="
"$BINDIR/llvm-bolt" --version 2>/dev/null | head -3 || true
echo "== regression =="
bash "$ROOT/scripts/final/run_regression.sh" "$ROOT"

echo "== correctness smoke =="
# smoke.py expects scripts/final next to build/; in the image both are under ROOT.
PYTHONPATH= python3 -I "$ROOT/scripts/final/smoke.py"

if [[ "${RUN_FULL:-1}" == "0" ]]; then
  echo "RUN_FULL=0: timing run skipped."
  exit 0
fi

if [[ "${PERF:-1}" != "0" ]] && perf stat -x, -e cycles -- true >/dev/null 2>&1; then
  echo "== 20 randomized rounds with perf stat =="
  PERF=1 python3 -I "$ROOT/scripts/final/run_measure.py"
else
  echo "perf stat unavailable/disabled; falling back to elapsed-time-only runs."
  PERF=0 python3 -I "$ROOT/scripts/final/run_measure.py"
fi
python3 -I "$ROOT/scripts/final/summarize.py"
sed -n '1,80p' "$ROOT/results/final/RESULTS_TABLE.md"
