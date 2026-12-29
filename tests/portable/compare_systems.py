# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Luiz Bizzio
# Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
"""Compares the fixed runs of two systems: the files fixed_runs_found.json that portable_tests.py wrote there.

    python -I -B tests/portable/compare_systems.py <FIRST.json> <SECOND.json> [...]

One line per run and variant. Weighted local search (wls_) must make the same moves everywhere: a difference is a failure.
Annealing (sa_) uses log and pow; a difference there is reported apart, as one of the floating point. Exit code 0 if all
runs are equal, 1 if a run of the weighted search differs, 3 if only annealing differs, 2 for a wrong command.
"""
import json
import sys
from pathlib import Path

FIELDS = ("exit", "traj", "steps", "smallest", "covers", "near")


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    found = [json.loads(Path(p).read_text(encoding="utf-8")) for p in sys.argv[1:]]
    for f, p in zip(found, sys.argv[1:]): print(f"{Path(p).parent.name}: {f['system']}; {f['processor']}")
    first, wls, sa = found[0], [], []
    for variant, runs in first["results"].items():
        for name, a in runs.items():
            other = [f["results"].get(variant, {}).get(name) for f in found[1:]]
            fields = sorted({k for b in other for k in FIELDS if b is None or b.get(k) != a.get(k)})
            print(f"{variant:10} {name:12} {'equal' if not fields else 'DIFFERENT: ' + ', '.join(fields)}")
            if fields: (sa if name.startswith("sa_") else wls).append(f"{variant} {name}")
    if wls: print(f"FAIL: the weighted search differs between the systems: {wls}")
    if sa: print(f"annealing differs (floating point of log or pow): {sa}")
    if not wls and not sa: print("all runs equal on all systems")
    return 1 if wls else 3 if sa else 0


if __name__ == "__main__": sys.exit(main())
