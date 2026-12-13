#!/usr/bin/env bash
# Stage exactly the files needed by docker/final/Dockerfile.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
CTX="$ROOT/build/docker_context"
rm -rf "$CTX"
mkdir -p "$CTX"
cd "$ROOT"

copy() { mkdir -p "$CTX/$(dirname "$1")"; cp -a "$1" "$CTX/$1"; }

cp docker/final/Dockerfile "$CTX/Dockerfile"
copy scripts/final/run_all.sh
copy scripts/final/run_measure.py
copy scripts/final/summarize.py
copy scripts/final/smoke.py
copy scripts/final/run_regression.sh
copy scripts/final/build_groups.sh
copy build/bench_redundant_move
copy build/bench_detokenizer
copy build/bench/bench_compute
copy profiles/final
copy profiles/compute.fdata
copy third_party/llama.cpp/models/ggml-vocab-gpt-2.gguf
copy benchmarks
copy results/final
copy patches/redundant_move.patch
copy README.md
copy FINAL_REPORT.md
copy FINAL_DESIGN.md
copy FINAL_OPPORTUNITY.md
for f in E3_REPORT.md E3_DIAGNOSIS.md E4_FEASIBILITY.md E5_INLINER_OPPORTUNITY.md E6_BCMP_OPPORTUNITY.md; do
  [[ -f "$f" ]] && copy "$f"
done

# Image paths: /agentbolt/bin + /agentbolt/build/final, matching run_all.sh.
mkdir -p "$CTX/bin"
cp -a build/llvm/bin/llvm-bolt build/llvm/bin/llvm-bolt.orig \
      build/llvm/bin/llvm-objdump build/llvm/bin/FileCheck "$CTX/bin/"
cp -a build/final "$CTX/build/final"
du -sh "$CTX"
