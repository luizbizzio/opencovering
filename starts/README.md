# Generator of starting coverings

| Field | Value |
|---|---|
| Date | 2026-12-26; in the release packages since 2026-12-30 |
| Source | `m2gen.py` is an **unchanged copy** of `research/phase3/stage5/scripts/m2gen.py` in the author's research records (not public), commit `23353e6` |
| SHA-256 of the copy | `b40dcb3af3dac61449371ad60e0d79ff404d8dfdc679ed0ce9d4a112e2e20b84`. The program compares it before every use |
| Needs | Python with numpy and numba; tested with Python 3.13.17, numpy 2.4.2 and numba 0.64.0. **The search program, the verifiers and the tests do not need them** |
| Where | In the repository and in both release packages, folder `starts/`. `make_starts.py` finds the verifiers in `tests/verification` (repository) or `verification` (package) |
| Preparation | AI-assisted (Anthropic Claude). No human review |

**What it does.** It gives every point of PG(3,q) 0, 1 or 2 copies, v in all, so that every plane has at most k. The planes, filled up to k points, are a covering for t = 3. It is no search: the number of blocks is about the number of planes, far above the known values.

| File | Content |
|---|---|
| `m2gen.py` | The copy |
| `make_starts.py` | Makes coverings for one cell. Writes the seed text, the SHA-256 of each file, the source, the weighting and the versions into `records.jsonl`. Each covering is checked by `verify.py` and `check_pairs.py` |

Run it from the folder of the repository or of a release package:

```text
python -X utf8 -B starts/make_starts.py <Q> <V> <K> <M2 or free> <PREFIX> <COUNT> <TRIES> <NEW FOLDER>
```

**Test on 2026-12-26: PASS,** with `test_starts.py`, which compares with stored results of the research records; both stay in the private archive ([docs/HISTORY.md](https://github.com/luizbizzio/opencovering/blob/main/docs/HISTORY.md)). All stored tries of eight cells were made again: 282 coverings, equal byte by byte, and 56 failures, which failed again. Cells: (36,11), (58,16), (60,14), (60,17), (61,14), (63,15), (67,16), (73,17). Python 3.13.17, numpy 2.4.2, numba 0.64.0, one computer.

**Install numpy and numba** in a virtual environment, so that nothing else changes; the commands of the main README make it as `venv` in the folder of the package. Windows: `python -m venv venv`, then `venv\Scripts\python -m pip install numpy numba`, and run the generator with `venv\Scripts\python`. Linux: `python3 -m venv venv`, then `venv/bin/python -m pip install numpy numba`, and run it with `venv/bin/python`; on Debian and Ubuntu `python3 -m venv` needs the package `python3-venv` (the message of Python names the exact package). Without numpy or numba the program prints one line with the command to install them and ends with exit code 2.

## How to choose the values

- **Q** is 4 or 5: the projective space PG(3,4) has 85 points and 85 planes of 21 points, PG(3,5) has 156 points and 156 planes of 31 points. Each point gets 0, 1 or 2 copies, V copies in all, so V is at most 170 (Q = 4) or 312 (Q = 5), and every plane must end with at most K copies. The covering has one block for each plane with at least 3 copies; equal blocks are merged.
- **M2** is the number of points with two copies. V − M2 points are used, so M2 must be at least V − 85 (Q = 4) or V − 156 (Q = 5), and at most V/2. `free` lets the generator choose it.
- **COUNT** is the number of coverings wanted, **TRIES** the largest number of tries. Each try has its own seed text, so the same values give the same files with the same versions of numpy and numba.
- **When fewer than COUNT are made,** the program says what to try: more TRIES, another M2 or `free`, the other Q, or a larger K, and it ends with exit code 3.

**Tested example** (2026-12-30, Python 3.13.17, numpy 2.4.2, numba 0.64.0, Windows, from the repository): C(100,27,3) with Q = 4 needs M2 ≥ 100 − 85 = 15. `make_starts.py 4 100 27 15 demo 2 10 starts100` made 2 coverings with 85 blocks in the first 2 tries, in about 3 seconds. With M2 = 5 it made none and printed that M2 must be at least 15; with K = 25 it made none in 10 tries and printed what to try. With Q = 5, V = 100, K = 21 and M2 = 0 it made 2 coverings with 155 blocks in 4 tries.

**Example of the main README,** for C(38,11,3): `make_starts.py 4 38 11 0 demo 1 50 starts38` gives a start with 85 blocks, and the search goes from it to 75 blocks in less than a second, where 107 random blocks had given no covering in 10 minutes (a test with 8 workers and two seeds). The start file had the same SHA-256 with numpy 2.4.2 and numba 0.64.0 (Python 3.13, Windows, from the repository) and with numpy 2.5.5 and numba 0.68.1 (Python 3.13 on Windows and Python 3.14 on Ubuntu 26.04 in WSL 2, from the release packages).

**Limits**

- Another version of numpy or numba can give other random numbers, so other coverings. The file and its SHA-256 are then the evidence, not the seed text.
- The ten cells of the first round of searches of the author's research (the "N5 plan") were left out of this test on purpose: in the research every run needed the author's authorization. That was a rule of the research process of the time, not a condition of this software.
