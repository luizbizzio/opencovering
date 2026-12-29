# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Luiz Bizzio
# Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
"""Verification of coverings with two separate programs from tests/verification. Functions only: run_tests.py calls them."""
import re
import subprocess
import sys
from itertools import combinations
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import common as c
from common import Stop

NAME = re.compile(r"cover_(\d+)_(\d+)_(\d+)_(\d+)(?:_w\d+)?\.txt(?:\.other(?:_\d)?)?")      # _w: below --lowest-target, each worker keeps its own
PROFILE_NAME = re.compile(r"profile\.csv\.cover(_\d+_\d+)?\.txt")      # written by `profile` in run G21, cell (56,13,3). From commit 3c on with the pair


def lines_of(path): return [line for line in Path(path).read_text(encoding="ascii").splitlines() if line.strip()]


def parameters(path):
    """v, k, t and number of blocks. The number in the name must be the number of lines."""
    path, found = Path(path), len(lines_of(path))
    if PROFILE_NAME.fullmatch(path.name): return (*c.CELLS["56"][:3], found)
    m = NAME.fullmatch(path.name)
    if not m: raise Stop("error", f"unexpected name of a covering: {path.name}")
    out = tuple(map(int, m.groups()))
    if out[3] != found: raise Stop("error", f"{path.name} has {found} blocks")
    if out[:3] not in c.BY_PARAMETERS: raise Stop("error", f"covering of an unknown cell: {path.name}")
    return out


def find(folder): return sorted(p for p in Path(folder).rglob("*") if p.is_file() and (p.name.startswith("cover_") or PROFILE_NAME.fullmatch(p.name)))
def lowest(p): return c.BY_PARAMETERS[p[:3]].lowest


def call(program, *args):
    r = subprocess.run([sys.executable, "-I", "-B", str(c.repo() / "tests" / "verification" / program), *map(str, args)], capture_output=True, stdin=subprocess.DEVNULL)
    text = r.stdout.decode("utf-8", "replace").strip().splitlines() + r.stderr.decode("utf-8", "replace").strip().splitlines()
    return r.returncode, text or ["no output"]


def first_program(path, v, k, t, blocks):
    code, text = call("verify.py", v, k, t, path, "--blocks", blocks)
    return code, text, code == 0 and text[-1] == f"VALID: ({v},{k},{t}) covering with {blocks} blocks"


def second_program(path, v, k, t, blocks):
    if t == 3:
        code, text = call("check_pairs.py", v, k, path)
        return code, text, code == 0 and text[-1] == f"COVERING: ({v},{k},3) with {blocks} blocks"
    code, text = call("check_t2.py", v, k, path)
    pairs = v * (v - 1) // 2
    return code, text, code == 0 and text[-1] == f"COVERING: ({v},{k},2) with {blocks} blocks, {pairs} of {pairs} pairs"


def check(path):
    """Both programs on one file. Returns the answers and whether both accept it."""
    p = parameters(path)
    one, two = first_program(path, *p), second_program(path, *p)
    return {"first": one[1][-1], "second": two[1][-1]}, one[2] and two[2]


def without_one_block(path, t):
    """The covering without the first block that covers a t-subset alone. So the rest is certainly not a covering."""
    lines, count = lines_of(path), {}
    for line in lines:
        for s in combinations(sorted(map(int, line.split())), t): count[s] = count.get(s, 0) + 1
    for n, line in enumerate(lines):
        if any(count[s] == 1 for s in combinations(sorted(map(int, line.split())), t)): return "\n".join(lines[:n] + lines[n + 1:]) + "\n"
    raise Stop("error", "no block of the covering is needed; another file is necessary for the test")


def test_rejection(path):
    """Both programs must reject a damaged covering, and for the right reason."""
    v, k, t, blocks = parameters(path)
    target = c.records_folder() / "controls" / f"damaged_{v}_{k}_{t}_{blocks - 1}.txt"
    c.write_new(target, without_one_block(path, t))
    one, two = first_program(target, v, k, t, blocks - 1), second_program(target, v, k, t, blocks - 1)
    good = one[0] == 1 and "uncovered" in one[1][-1] and two[0] == 1 and ("NOT A COVERING" if t == 3 else "uncovered") in two[1][-1]
    c.record("verifier_tests", t=t, source=Path(path).relative_to(c.WORK).as_posix(), first=one[1][-1], second=two[1][-1], rejected=good)
    if not good: raise Stop("error", f"a program did not reject a damaged covering, t = {t}")


def improvement(paths, where):
    """A covering below the lowest authorized target: keep, copy, verify, stop."""
    kept = []
    for path in paths:
        target = c.records_folder() / "unexpected" / where / path.parent.name / path.name
        c.write_new(target, path.read_bytes())
        answers, valid = check(target)
        kept.append({"file": path.relative_to(c.WORK).as_posix(), "sha256": c.sha256_file(target), "accepted_by_both": valid, **answers})
    if not all(k["accepted_by_both"] for k in kept): raise Stop("invalid covering", f"{where}: covering below the lowest target, not accepted by both programs", kept)
    raise Stop("improvement", f"{where}: covering below the lowest authorized target. No claim of originality", kept)


def scan(folder, where):
    """After each program run: names, numbers of blocks, and coverings below the lowest authorized target."""
    below = [p for p in find(folder) if parameters(p)[3] < lowest(parameters(p))]
    if below: improvement(below, where)


if __name__ == "__main__": print(__doc__)
