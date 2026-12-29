# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Luiz Bizzio
# Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
"""Makes starting coverings from weightings of PG(3,q). It is no search: nothing here looks for a small number of blocks.

  python -X utf8 -B make_starts.py Q V K M2 PREFIX COUNT TRIES NEW_FOLDER

Q 4 or 5. M2: number of doubled points, or "free" for the free generator. Try i has the seed text "PREFIX-Q-V-K-ARM-M2-i", from which all random numbers
follow. It ends after COUNT coverings or TRIES tries. For each covering NEW_FOLDER gets start_<i>.txt, and records.jsonl gets one line for every try.
Needs numpy and numba. The mathematics is in m2gen.py, an unchanged copy, see README.md."""
import hashlib
import importlib.util
import json
import os
import platform
import random
import subprocess
import sys
import tempfile
from pathlib import Path

os.environ.setdefault("NUMBA_CACHE_DIR", str(Path(tempfile.gettempdir()) / "opencovering_numba"))      # nothing is written into the repository
sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
SOURCE_SHA256 = "b40dcb3af3dac61449371ad60e0d79ff404d8dfdc679ed0ce9d4a112e2e20b84"
SOURCE = "research records of the author (not public), commit 23353e6, research/phase3/stage5/scripts/m2gen.py"


def sha(path): return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def generator():
    path = HERE / "m2gen.py"
    if sha(path) != SOURCE_SHA256: raise SystemExit("ERROR: m2gen.py is not the unchanged copy")
    spec = importlib.util.spec_from_file_location("m2gen", path)
    m = importlib.util.module_from_spec(spec); sys.modules["m2gen"] = m; spec.loader.exec_module(m)
    m.weighting(4, 40, 14, random.Random(0), m2=0, steps=1000)     # compiles once, with random numbers of its own
    return m


def one(m, q, v, k, m2, seed):
    """The weighting and the text of the covering for one seed text, or None. Same calls and order as m2_validate.py of stage 5."""
    rng = random.Random(seed)
    w, info = m.weighting(q, v, k, rng, m2=m2)
    if w is None: return None, None, info
    text = "".join(" ".join(map(str, b)) + "\n" for b in m.blocks(q, w, v, k, rng))
    return w, text, {**info, **m.features(q, w, v, k)}


def verified(path, v, k):
    """The answers of the two verifiers of this repository."""
    d = HERE.parent / "tests" / "verification"
    n = len(Path(path).read_text(encoding="ascii").splitlines())
    a = [subprocess.run([sys.executable, "-I", "-B", str(d / x[0]), *map(str, x[1:])], capture_output=True, text=True).stdout.strip().splitlines()[-1:] for x in
         (("verify.py", v, k, 3, path, "--blocks", n), ("check_pairs.py", v, k, path))]
    return n, a == [[f"VALID: ({v},{k},3) covering with {n} blocks"], [f"COVERING: ({v},{k},3) with {n} blocks"]]


def checked(argv):
    """The arguments, or a message: impossible values would let the generator loop for ever (review of 1.0.0, S8)."""
    try:
        q, v, k, m2 = int(argv[0]), int(argv[1]), int(argv[2]), None if argv[3] == "free" else int(argv[3])
        count, tries = int(argv[5]), int(argv[6])
    except ValueError:
        return None, "Q, V, K, COUNT and TRIES must be whole numbers, M2 a whole number or free"
    if q not in (4, 5): return None, "Q must be 4 or 5"
    points = q ** 3 + q ** 2 + q + 1      # a weighting gives each point at most two copies
    if not 3 <= k <= v <= 2 * points: return None, f"need 3 <= K <= V <= {2 * points} for Q = {q}"
    if m2 is not None and not 0 <= m2 <= v // 2: return None, f"M2 must be free or from 0 to V/2 = {v // 2}"
    if count < 1 or tries < 1: return None, "COUNT and TRIES must be at least 1"
    return (q, v, k, m2, argv[4], count, tries, Path(argv[7])), ""


def main(argv):
    if len(argv) != 8: print(__doc__); return 2
    values, why = checked(argv)
    if values is None: print(f"ERROR: {why}", file=sys.stderr); return 2
    q, v, k, m2, prefix, count, tries, out = values
    import numba, numpy
    out.mkdir(parents=True)
    m, made = generator(), 0
    for i in range(tries):
        if made == count: break
        seed = f"{prefix}-{q}-{v}-{k}-{'free' if m2 is None else 'g1'}-{-1 if m2 is None else m2}-{i}"
        w, text, info = one(m, q, v, k, m2, seed)
        r = {"cell": [v, k, 3], "q": q, "seed": seed, "made": w is not None, **info}
        if w is not None:
            path = out / f"start_{i}.txt"
            with open(path, "x", encoding="ascii", newline="\n") as f: f.write(text)
            n, right = verified(path, v, k)
            if not right: raise SystemExit(f"ERROR: {path} was not accepted by both verifiers")
            made += 1
            r.update(file=path.name, sha256=sha(path), blocks=n, verified_by=["verify.py", "check_pairs.py"], weights="".join(map(str, w)))
        r.update(source=SOURCE, source_sha256=SOURCE_SHA256, program_sha256=sha(__file__), python=platform.python_version(), numpy=numpy.__version__, numba=numba.__version__)
        with open(out / "records.jsonl", "a", encoding="utf-8", newline="\n") as f: f.write(json.dumps(r) + "\n")
    print(f"{made} starting coverings of ({v},{k}) in {out}")
    return 0 if made == count else 3


if __name__ == "__main__": sys.exit(main(sys.argv[1:]))
