# Generator of starting coverings

| Field | Value |
|---|---|
| Date | 2026-12-26 |
| Source | `m2gen.py` is an **unchanged copy** of `research/phase3/stage5/scripts/m2gen.py` in the author's research records (not public), commit `23353e6` |
| SHA-256 of the copy | `b40dcb3af3dac61449371ad60e0d79ff404d8dfdc679ed0ce9d4a112e2e20b84`. The program compares it before every use |
| Needs | Python 3.13, numpy, numba. **The program and its tests do not need them** |
| Preparation | AI-assisted (Anthropic Claude). No human review |

**What it does.** It gives every point of PG(3,q) 0, 1 or 2 copies, v in all, so that every plane has at most k. The planes, filled up to k points, are a covering for t = 3. It is no search: the number of blocks is about the number of planes, far above the known values.

| File | Content |
|---|---|
| `m2gen.py` | The copy |
| `make_starts.py` | Makes coverings for one cell. Writes the seed text, the SHA-256 of each file, the source, the weighting and the versions into `records.jsonl`. Each covering is checked by `verify.py` and `check_pairs.py` |

```text
python -X utf8 -B starts/make_starts.py <Q> <V> <K> <M2 or free> <PREFIX> <COUNT> <TRIES> <NEW FOLDER>
```

**Test on 2026-12-26: PASS,** with `test_starts.py`, which compares with stored results of the research records; both stay in the private archive ([docs/HISTORY.md](../docs/HISTORY.md)). All stored tries of eight cells were made again: 282 coverings, equal byte by byte, and 56 failures, which failed again. Cells: (36,11), (58,16), (60,14), (60,17), (61,14), (63,15), (67,16), (73,17). Python 3.13.17, numpy 2.4.2, numba 0.64.0, one computer.

**Limits**

- Another version of numpy or numba can give other random numbers, so other coverings. The file and its SHA-256 are then the evidence, not the seed text.
- The ten cells of the first round of searches of the author's research (the "N5 plan") were left out of this test on purpose: in the research every run needed the author's authorization. That was a rule of the research process of the time, not a condition of this software.
