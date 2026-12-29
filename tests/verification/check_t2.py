# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Luiz Bizzio
# Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
"""Second check of a covering with t = 2: counts the covered pairs directly. Standard library only.

usage: python -I -B check_t2.py v k file
exit status: 0 covering, 1 rejected, 2 usage error or unreadable file

The file has one block per line: k different whole numbers from 1 to v. A table with one entry for each pair of points is
marked block by block, then the unmarked pairs are counted. Reads one file and writes nothing.
Shares no code with verify.py, check_pairs.py or the engine, and imports none of the N3 scripts.
"""
import sys


def main(argv):
    if len(argv) != 3 or not (argv[0].isdigit() and argv[1].isdigit()):
        print(__doc__)
        return 2
    v, k = int(argv[0]), int(argv[1])
    if not 2 <= k <= v:
        print("need 2 <= k <= v")
        return 2
    try:
        with open(argv[2], encoding="ascii") as f:
            lines = f.read().split("\n")
    except (OSError, UnicodeDecodeError) as e:
        print("cannot read the file:", type(e).__name__)
        return 2

    marked = [bytearray(v + 1) for _ in range(v + 1)]
    blocks = set()
    for number, line in enumerate(lines, 1):
        words = line.split()
        if not words:
            continue
        if not all(w.isdigit() for w in words):
            print(f"REJECTED: line {number} is not a list of whole numbers")
            return 1
        block = sorted(int(w) for w in words)
        if len(block) != k or block[0] < 1 or block[-1] > v or any(a == b for a, b in zip(block, block[1:])):
            print(f"REJECTED: line {number} is not a block of {k} different points from 1 to {v}")
            return 1
        if tuple(block) in blocks:
            print(f"REJECTED: line {number} repeats a block")
            return 1
        blocks.add(tuple(block))
        for i, a in enumerate(block):
            for b in block[i + 1:]:
                marked[a][b] = 1

    pairs = v * (v - 1) // 2
    covered = sum(sum(row) for row in marked)
    if covered != pairs:
        print(f"REJECTED: {pairs - covered} of {pairs} pairs uncovered")
        return 1
    print(f"COVERING: ({v},{k},2) with {len(blocks)} blocks, {covered} of {pairs} pairs")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
