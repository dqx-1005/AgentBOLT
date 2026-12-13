#!/usr/bin/env python3
"""Summarize results/final/raw.csv into summary.csv, paired.csv, RESULTS_TABLE.md."""
import csv
import os
import statistics as st

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
RAW = os.path.join(ROOT, "results", "final", "raw.csv")
OUT = os.path.dirname(RAW)
WORKLOADS = ["redundant_move", "detokenizer", "compute"]
GROUPS = ["Baseline", "Disabled", "Optimized"]
METRICS = ["elapsed_ms", "cycles", "instructions", "ipc", "branches",
           "branch_misses", "branch_miss_pct", "l1i_misses", "l1i_mpki"]
COMPARISONS = [("Optimized", "Baseline"), ("Optimized", "Disabled"),
               ("Disabled", "Baseline")]


def fmt(v, digits=3):
    if v == "":
        return ""
    return f"{v:.{digits}f}"


def main():
    rows = list(csv.DictReader(open(RAW)))
    by = {}
    for r in rows:
        by.setdefault((r["workload"], r["group"]), []).append(r)

    summary = []
    for wl in WORKLOADS:
        for g in GROUPS:
            rs = by[(wl, g)]
            for m in METRICS:
                vals = [float(r[m]) for r in rs if r[m] != ""]
                if not vals:
                    summary.append({"workload": wl, "group": g, "metric": m,
                                    "n": 0, "mean": "", "median": "",
                                    "stddev": "", "min": "", "max": ""})
                    continue
                summary.append({
                    "workload": wl, "group": g, "metric": m, "n": len(vals),
                    "mean": round(st.mean(vals), 6),
                    "median": round(st.median(vals), 6),
                    "stddev": round(st.stdev(vals), 6),
                    "min": round(min(vals), 6), "max": round(max(vals), 6),
                })
    with open(os.path.join(OUT, "summary.csv"), "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(summary[0]))
        w.writeheader(); w.writerows(summary)

    paired = []
    for wl in WORKLOADS:
        rounds = sorted({int(r["round"]) for r in rows if r["workload"] == wl})
        idx = {(r["workload"], r["group"], int(r["round"])): r for r in rows}
        for a, b in COMPARISONS:
            for m in METRICS:
                diffs, pcts = [], []
                for rnd in rounds:
                    va = idx[(wl, a, rnd)][m]
                    vb = idx[(wl, b, rnd)][m]
                    if va == "" or vb == "" or float(vb) == 0:
                        continue
                    va, vb = float(va), float(vb)
                    diffs.append(va - vb)
                    pcts.append(100.0 * (va - vb) / vb)
                if not diffs:
                    continue
                paired.append({
                    "workload": wl, "comparison": f"{a}_vs_{b}", "metric": m,
                    "n": len(diffs),
                    "mean_abs": round(st.mean(diffs), 6),
                    "mean_pct": round(st.mean(pcts), 4),
                    "median_pct": round(st.median(pcts), 4),
                    "stdev_pct": round(st.stdev(pcts), 4) if len(pcts) > 1 else 0,
                })
    with open(os.path.join(OUT, "paired.csv"), "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(paired[0]))
        w.writeheader(); w.writerows(paired)

    def get(wl, comp, metric, field="mean_pct"):
        return next((p[field] for p in paired
                     if p["workload"] == wl and p["comparison"] == comp
                     and p["metric"] == metric), None)

    def meanv(wl, g, metric):
        return next((s["mean"] for s in summary if s["workload"] == wl
                     and s["group"] == g and s["metric"] == metric), None)

    def pct(v):
        return "n/a" if v is None else f"{v:+.2f}%"

    def num(v, spec):
        return "n/a" if v is None or v == "" else format(v, spec)

    lines = [
        "# Final results table: redundant register-move elimination",
        "",
        "3 workloads x 3 groups x 20 randomized rounds (180 runs), CPU 2,",
        "`perf stat`, each round's group order shuffled with a recorded seed.",
        "Baseline = original BOLT; Disabled = patched BOLT, option off;",
        "Optimized = patched BOLT, `--eliminate-redundant-moves`.",
        "",
        "Percent changes are paired per round; negative is lower/faster.",
        "",
        "| Workload | Comparison | Runtime | Cycles | Instructions | IPC | Branch misses | L1i misses |",
        "|---|---|---:|---:|---:|---:|---:|---:|",
    ]
    for wl in WORKLOADS:
        for a, b in COMPARISONS[:2]:
            comp = f"{a}_vs_{b}"
            lines.append(
                f"| {wl} | {a} vs {b} | "
                + " | ".join(
                    pct(get(wl, comp, m))
                    for m in ["elapsed_ms", "cycles", "instructions", "ipc",
                              "branch_misses", "l1i_misses"])
                + " |")
    lines += ["", "## Absolute means", "",
              "| Workload | Group | Runtime (ms) | Cycles | Instructions | IPC | Branch misses |",
              "|---|---|---:|---:|---:|---:|---:|"]
    for wl in WORKLOADS:
        for g in GROUPS:
            lines.append(
                f"| {wl} | {g} | {num(meanv(wl, g, 'elapsed_ms'), '.2f')} | "
                f"{num(meanv(wl, g, 'cycles'), ',.0f')} | "
                f"{num(meanv(wl, g, 'instructions'), ',.0f')} | "
                f"{num(meanv(wl, g, 'ipc'), '.4f')} | "
                f"{num(meanv(wl, g, 'branch_misses'), ',.0f')} |")
    lines += ["", "## Static removal and code size", "",
              "| Workload | Static self-moves removed | `.text` Baseline/Disabled | `.text` Optimized | `.text` delta |",
              "|---|---:|---:|---:|---:|",
              "| redundant_move | 1 | 486 | 486 | 0 (alignment padding) |",
              "| detokenizer | 9 | 201656 | 201528 | -128 bytes |",
              "| compute | 0 | 80505 | 80505 | 0 |",
              "", "Source: `results/final/summary.csv`, `paired.csv`, `raw.csv`."]
    open(os.path.join(OUT, "RESULTS_TABLE.md"), "w").write("\n".join(lines) + "\n")
    print("wrote summary.csv, paired.csv, RESULTS_TABLE.md")


if __name__ == "__main__":
    main()
