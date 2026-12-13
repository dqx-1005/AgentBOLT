#!/usr/bin/env python3
"""Small deterministic correctness check for the three final workloads."""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CASES = {
    "redundant_move": ["1000000"],
    "detokenizer": ["2000", "100"],
    "compute": ["--iterations", "1000", "--warmup", "20"],
}
GROUPS = ["Baseline", "Disabled", "Optimized"]
KEYS = ["checksum", "tokens", "chars", "steps", "mask_evals"]


def result(binary, args):
    p = subprocess.run([binary] + args, capture_output=True, text=True)
    line = next((l for l in p.stdout.splitlines() if l.startswith("RESULT ")), "")
    return dict(re.findall(r"(\w+)=([^\s]+)", line)), p.returncode, p.stdout + p.stderr


def main():
    failed = False
    for wl, args in CASES.items():
        ref = None
        for g in GROUPS:
            binary = os.path.join(ROOT, "build", "final", wl, g)
            values, rc, output = result(binary, args)
            key = tuple(values.get(k) for k in KEYS)
            if rc != 0 or not values:
                print(f"FAIL {wl} {g}: rc={rc}\n{output}")
                failed = True
                continue
            if ref is None:
                ref = key
            elif key != ref:
                print(f"FAIL {wl} {g}: {key} != {ref}")
                failed = True
                continue
            print(f"OK {wl:15s} {g:9s} checksum={values.get('checksum')}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
