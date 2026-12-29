#!/usr/bin/env python3
"""Second, separately written check that a file is a (v,k,3) covering design. Standard library only.

usage: python check_pairs.py v k file
exit status: 0 covering, 1 rejected, 2 usage error or unreadable file

Method: for every pair {a,b}, take the union of the blocks that contain both a and b. The file is a
(v,k,3) covering exactly when every such union contains all v points, because a triple {a,b,c} is
covered iff some block holds a, b and c. Blocks are bit masks (Python integers), so every test is
exact integer arithmetic. The program shares no code with verify.py.

Changed in OpenCovering 1.0.0 against the copy in covering-designs v1.3.0 (review of 1.0.0, S4): impossible
parameters (k < 3, k > v), an empty file, a wrong number of arguments and an unreadable file are refused,
where an empty loop over the pairs had reported a covering. The check itself is unchanged.
"""
import sys


def usage(text):
    print(f"ERROR: {text}\nusage: python check_pairs.py v k file", file=sys.stderr)
    sys.exit(2)


def main():
    if len(sys.argv) != 4:
        usage("three arguments are needed")
    try:
        v, k = int(sys.argv[1]), int(sys.argv[2])
    except ValueError:
        usage("v and k must be whole numbers")
    if not 3 <= k <= v:
        usage(f"need 3 <= k <= v, not v = {v}, k = {k}")
    try:
        with open(sys.argv[3], encoding="ascii") as f:
            lines = f.read().splitlines()
    except (OSError, UnicodeDecodeError) as e:
        usage(f"cannot read {sys.argv[3]}: {e}")
    blocks = []
    for n, line in enumerate(lines, 1):
        if not line.strip():
            continue
        try:
            pts = [int(x) for x in line.split()]
        except ValueError:
            sys.exit(f"line {n}: not {k} distinct points in 1..{v}")
        if len(pts) != k or len(set(pts)) != k or not all(1 <= p <= v for p in pts):
            sys.exit(f"line {n}: not {k} distinct points in 1..{v}")
        blocks.append(sum(1 << (p - 1) for p in pts))
    if not blocks:
        sys.exit("no block")
    if len(set(blocks)) != len(blocks):
        sys.exit("repeated block")
    full = (1 << v) - 1
    on = [[i for i, m in enumerate(blocks) if m >> p & 1] for p in range(v)]
    for a in range(v):
        sa = set(on[a])
        for b in range(a + 1, v):
            union = 0
            for i in on[b]:
                if i in sa:
                    union |= blocks[i]
            if union != full:
                c = next(c for c in range(v) if not union >> c & 1)
                sys.exit(f"NOT A COVERING: triple {{{a + 1},{b + 1},{c + 1}}} is in no block")
    print(f"COVERING: ({v},{k},3) with {len(blocks)} blocks")


if __name__ == "__main__":
    main()
