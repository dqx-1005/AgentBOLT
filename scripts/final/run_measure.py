#!/usr/bin/env python3
"""Final experiment: 3 workloads x 3 groups x 20 randomized rounds."""
import csv
import os
import random
import re
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
WORKLOADS = {
    "redundant_move": {
        "binary": "build/final/redundant_move/{group}",
        "args": ["200000000"],
    },
    "detokenizer": {
        "binary": "build/final/detokenizer/{group}",
        "args": ["500000", "1000"],
    },
    "compute": {
        "binary": "build/final/compute/{group}",
        "args": ["--iterations", "25000", "--warmup", "100"],
    },
}
GROUPS = ["Baseline", "Disabled", "Optimized"]
EVENTS = "cycles,instructions,branches,branch-misses,L1-icache-load-misses"
CPU = os.environ.get("CPU", "2")
USE_PERF = os.environ.get("PERF", "1") != "0"
FIELDS = [
    "workload", "round", "seed", "order_pos", "order", "group",
    "elapsed_ns", "elapsed_ms", "checksum", "tokens", "chars", "rc",
    "cycles", "instructions", "branches", "branch_misses",
    "ipc", "branch_miss_pct", "l1i_misses", "l1i_mpki",
]


def parse_result(out):
    for line in out.splitlines():
        if line.startswith("RESULT "):
            return dict(re.findall(r"(\w+)=([^\s]+)", line))
    return {}


def parse_perf(path):
    vals = {}
    with open(path, errors="replace") as f:
        for line in f:
            p = line.strip().split(",")
            if len(p) < 3:
                continue
            val, event = p[0].strip(), p[2].strip()
            if not val or val.startswith("<"):
                continue
            try:
                vals[event] = int(val)
            except ValueError:
                pass
    return vals


def run_one(workload, group, outdir):
    binary = os.path.join(ROOT, WORKLOADS[workload]["binary"].format(group=group))
    args = WORKLOADS[workload]["args"]
    perf = os.path.join(outdir, f"{workload}_{group}.perf")
    if USE_PERF:
        cmd = ["perf", "stat", "-x,", "-e", EVENTS, "-o", perf, "--",
               "taskset", "-c", CPU, binary] + args
        p = subprocess.run(cmd, capture_output=True, text=True)
        return parse_result(p.stdout), parse_perf(perf), p.stdout, p.returncode
    p = subprocess.run(["taskset", "-c", CPU, binary] + args,
                       capture_output=True, text=True)
    return parse_result(p.stdout), {}, p.stdout, p.returncode


def main():
    outdir = os.path.join(ROOT, "results", "final", "runs")
    os.makedirs(outdir, exist_ok=True)
    raw = os.path.join(ROOT, "results", "final", "raw.csv")

    # Correctness first: one run per group/workload, same output required.
    for wl in WORKLOADS:
        ref = None
        for g in GROUPS:
            res, _, out, rc = run_one(wl, g, outdir)
            if rc != 0 or not res:
                print(f"CORRECTNESS FAIL {wl} {g} rc={rc}\n{out}", file=sys.stderr)
                return 1
            key = (res.get("checksum"), res.get("tokens"), res.get("chars"),
                   res.get("steps"), res.get("mask_evals"))
            if ref is None:
                ref = key
            elif key != ref:
                print(f"CORRECTNESS MISMATCH {wl} {g}: {key} != {ref}", file=sys.stderr)
                return 1
            print(f"correctness {wl:15s} {g:9s} checksum={res.get('checksum')}")

    time.sleep(5)
    rows = []
    base_seed = 20261209
    for wi, wl in enumerate(WORKLOADS):
        for rnd in range(1, 21):
            seed = base_seed + wi * 1000 + rnd
            order = GROUPS[:]
            random.Random(seed).shuffle(order)
            order_str = ">".join(order)
            print(f"{wl} round={rnd} seed={seed} order={order_str}", flush=True)
            for pos, g in enumerate(order):
                res, perf, out, rc = run_one(wl, g, outdir)
                cyc = perf.get("cycles")
                ins = perf.get("instructions")
                br = perf.get("branches")
                bm = perf.get("branch-misses")
                l1i = perf.get("L1-icache-load-misses")
                row = {
                    "workload": wl, "round": rnd, "seed": seed,
                    "order_pos": pos, "order": order_str, "group": g,
                    "elapsed_ns": res.get("elapsed_ns", ""),
                    "elapsed_ms": round(int(res["elapsed_ns"]) / 1e6, 4)
                        if res.get("elapsed_ns") else "",
                    "checksum": res.get("checksum", ""),
                    "tokens": res.get("tokens", ""), "chars": res.get("chars", ""),
                    "rc": rc,
                    "cycles": cyc if cyc is not None else "",
                    "instructions": ins if ins is not None else "",
                    "branches": br if br is not None else "",
                    "branch_misses": bm if bm is not None else "",
                    "ipc": round(ins / cyc, 4) if cyc and ins else "",
                    "branch_miss_pct": round(100.0 * bm / br, 4) if br and bm is not None else "",
                    "l1i_misses": l1i if l1i is not None else "",
                    "l1i_mpki": round(1000.0 * l1i / ins, 4) if l1i is not None and ins else "",
                }
                rows.append(row)
                print(f"  pos={pos} {g:9s} {row['elapsed_ms']:>9} ms "
                      f"checksum={row['checksum']} rc={rc}", flush=True)
    with open(raw, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=FIELDS)
        w.writeheader()
        w.writerows(rows)
    print(f"wrote {raw} rows={len(rows)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
