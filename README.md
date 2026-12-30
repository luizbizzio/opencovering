# OpenCovering

[![tests](https://github.com/luizbizzio/opencovering/actions/workflows/tests.yml/badge.svg)](https://github.com/luizbizzio/opencovering/actions/workflows/tests.yml)
[![licence: GPL-3.0-or-later](https://img.shields.io/badge/licence-GPL--3.0--or--later-blue)](LICENSE)

OpenCovering is a search program for covering designs C(v,k,t) with t = 2 or 3, for Windows and Linux. It looks for coverings with few blocks and writes every result to a file that you can check. An earlier version of it found 17 coverings that were published in [covering-designs](https://github.com/luizbizzio/covering-designs), and each of them can be checked with separate verifiers that share no code with the search.

![The live screen of OpenCovering: a search for C(18,7,3) with the target 32 and 8 workers, after 15 seconds](https://raw.githubusercontent.com/luizbizzio/opencovering/main/docs/images/screen.png)

[Download](https://github.com/luizbizzio/opencovering/releases) · [Quick start](#quick-start) · [Results](#what-it-has-found) · [Documentation](https://github.com/luizbizzio/opencovering/blob/main/docs/USAGE.md)

A covering design C(v,k,t) is a set of blocks, subsets of size k of v points, such that every subset of t points lies in at least one block. The question is how few blocks are enough. OpenCovering starts from a covering or from random blocks, removes a block, moves points until every t-subset is covered again, and repeats. Up to version 0.1.0 it was called CovSearch. Changes: [CHANGELOG.md](CHANGELOG.md).

## What it has found

Six of the 17 coverings found by version 0.1.0, as published in covering-designs:

| Cell | Blocks | covering-designs |
|---|---:|---|
| C(38,11,3) | 71 | 1.2.0 |
| C(65,15,3) | 132 | 1.2.0 |
| C(96,21,3) | 143 | 1.2.0 |
| C(77,21,3) | 78 | 1.3.0 |
| C(82,19,3) | 133 | 1.3.0 |
| C(84,19,3) | 138 | 1.3.0 |

A covering proves an upper bound only. All 17, and the coverings that came from other methods: [docs/RECORDS_BY_ENGINE.md](https://github.com/luizbizzio/opencovering/blob/main/docs/RECORDS_BY_ENGINE.md). Current values: the [Covering Repository](https://coveringrepository.com/).

## What it offers

- **A live screen** on a terminal, and plain output with a JSON result for scripts.
- **Stop and resume:** Ctrl+C saves the state of every worker; `--resume 1` continues with the same moves.
- **Repeatable runs:** the same program, input, options and seed, with one worker and `--max-steps`, give the same moves, on Windows and on Linux.
- **Separate verifiers** for every covering it writes, and a log with every option and the hashes of the input files.
- **A report** of one or more run folders, in Markdown or HTML (`tools/report.py`).

## Quick start

A [release](https://github.com/luizbizzio/opencovering/releases) has `opencovering-1.0.0-windows-x86_64.zip` (Windows 11 and Windows Server 2022 tested) and `opencovering-1.0.0-linux-x86_64.tar.gz` (glibc 2.35 or later; Ubuntu 22.04, 24.04 and 26.04 tested), each with a `.sha256` file. They hold the programs `opencovering_fast` (for searches) and `opencovering` (without optimizations), the verifiers in `verification/`, a starting file in `data/`, the start generator in `starts/`, `tools/report.py` and the licence files. The processor needs AVX2 (x86-64-v3); the verifiers need Python 3.8 or later. **The Windows program is not signed,** so Windows may show a warning; compare the SHA-256 first.

**Windows** (PowerShell, in the folder of the download; the first command must print `True`):

```powershell
(Get-FileHash opencovering-1.0.0-windows-x86_64.zip -Algorithm SHA256).Hash.ToLower() -eq (Get-Content opencovering-1.0.0-windows-x86_64.zip.sha256).Split(" ")[0]
Expand-Archive opencovering-1.0.0-windows-x86_64.zip .
cd opencovering-1.0.0-windows-x86_64
.\opencovering_fast.exe search --v 13 --k 4 --t 2 --target 13 --lowest-target 13 --init random --start 16 --max-steps 40000 --seed 77 --threads 1 --dir run1
python -I -B verification\verify.py 13 4 2 run1\cover_13_4_2_13.txt --blocks 13
python -I -B verification\check_t2.py 13 4 run1\cover_13_4_2_13.txt
```

**Linux** (in the folder of the download; the first command must print `OK`):

```sh
sha256sum -c opencovering-1.0.0-linux-x86_64.tar.gz.sha256
tar -xzf opencovering-1.0.0-linux-x86_64.tar.gz
cd opencovering-1.0.0-linux-x86_64
./opencovering_fast search --v 13 --k 4 --t 2 --target 13 --lowest-target 13 --init random --start 16 --max-steps 40000 --seed 77 --threads 1 --dir run1
python3 -I -B verification/verify.py 13 4 2 run1/cover_13_4_2_13.txt --blocks 13
python3 -I -B verification/check_t2.py 13 4 run1/cover_13_4_2_13.txt
```

This finds the known covering C(13,4,2) = 13, the projective plane of order 3, in less than a second, and checks it with both verifiers.

**A second example, from random blocks:** a covering C(18,7,3) with 33 blocks, in a few seconds (its Schönheim lower bound is 31). One worker and a fixed number of steps, so the run makes the same moves on Windows and on Linux.

```powershell
.\opencovering_fast.exe search --v 18 --k 7 --t 3 --target 33 --lowest-target 33 --init random --start 45 --max-steps 3000000 --seed 2 --threads 1 --dir run2
python -I -B verification\verify.py 18 7 3 run2\cover_18_7_3_33.txt --blocks 33
python -I -B verification\check_pairs.py 18 7 run2\cover_18_7_3_33.txt
```

```sh
./opencovering_fast search --v 18 --k 7 --t 3 --target 33 --lowest-target 33 --init random --start 45 --max-steps 3000000 --seed 2 --threads 1 --dir run2
python3 -I -B verification/verify.py 18 7 3 run2/cover_18_7_3_33.txt --blocks 33
python3 -I -B verification/check_pairs.py 18 7 run2/cover_18_7_3_33.txt
```

## Search your own case

**The start matters most.** From random blocks the program is good for small cells, such as the two examples above. For middle and large cells use a structured start, as was done for the 17 coverings. In a test (8 workers, 10 minutes, two seeds for each cell), random blocks at 1.5 times the published value gave no covering at all for C(38,11,3), C(57,13,3) and C(65,15,3); the published coverings of these cells, with 71, 136 and 132 blocks, were found by searches from structured starts.

C(57,13,3) from a structured start with 155 blocks (`data/seed_57_13.txt`) down to 136, the value published in covering-designs 1.1.0; it usually takes about a second (on Linux write `./opencovering_fast` and `/`):

```powershell
.\opencovering_fast.exe search --v 57 --k 13 --t 3 --child data\seed_57_13.txt --target 136 --lowest-target 136 --seconds 120 --threads 4 --seed 1 --dir run3
```

**Make a start** for t = 3 with `starts/make_starts.py`, in the release packages and in the repository. It gives the points of PG(3,q), q = 4 or 5, weights so that v points remain, and fills up the planes to k points. It needs Python with numpy and numba; the commands below put them in a virtual environment `venv` in the folder of the package. For C(38,11,3) this gave a start with 85 blocks, and the search went from it to 75 blocks in less than a second, where 107 random blocks had given no covering in 10 minutes. Other versions of numpy or numba can give another file. How to choose the values: [starts/README.md](https://github.com/luizbizzio/opencovering/blob/main/starts/README.md).

```powershell
python -m venv venv
venv\Scripts\python -m pip install numpy numba
venv\Scripts\python -X utf8 -B starts\make_starts.py 4 38 11 0 demo 1 50 starts38
.\opencovering_fast.exe search --v 38 --k 11 --t 3 --child starts38\start_0.txt --target 75 --lowest-target 75 --seconds 120 --threads 4 --seed 1 --dir run4
python -I -B verification\verify.py 38 11 3 run4\cover_38_11_3_75.txt --blocks 75
python -I -B verification\check_pairs.py 38 11 run4\cover_38_11_3_75.txt
```

On Linux (on Debian and Ubuntu, `python3 -m venv` needs the package `python3-venv`):

```sh
python3 -m venv venv
venv/bin/python -m pip install numpy numba
venv/bin/python -X utf8 -B starts/make_starts.py 4 38 11 0 demo 1 50 starts38
./opencovering_fast search --v 38 --k 11 --t 3 --child starts38/start_0.txt --target 75 --lowest-target 75 --seconds 120 --threads 4 --seed 1 --dir run4
python3 -I -B verification/verify.py 38 11 3 run4/cover_38_11_3_75.txt --blocks 75
python3 -I -B verification/check_pairs.py 38 11 run4/cover_38_11_3_75.txt
```

| Option | Meaning |
|---|---|
| `--v --k --t` | The cell: t = 2 or 3, t < k < v < 128, k ≤ 32; t ≥ 4 is not supported in this version |
| `--target B` | Stop at a covering with B blocks |
| `--lowest-target N` | The smallest number of blocks that you accept, at most B; a covering below it is kept and ends the run with exit code 4 |
| `--dir FOLDER` | A new folder for each search; the program deletes its own `*.tmp` files there |
| `--child FILE` or `--init random --start S` | Start from a file of blocks, or from S random blocks |
| `--threads W` | Independent workers, each with its own random numbers |
| `--seconds S`, `--max-steps M`, `--seed X` | Time limit, step limit of each worker, random numbers |

- **Exit codes:** 0 target reached, 3 ended without it, 4 a covering below `--lowest-target` was kept, 1 error.
- **When the default gets stuck,** `--portfolio c8,u1` is worth trying: the workers alternate between the two weight rules, so use at least 2 threads. It did better than the default in short tests on a few cells; this is not shown in general.
- **Highly symmetric coverings,** such as C(22,6,3) = 77 or C(57,8,2) = 57, are usually not found by this kind of search.
- **More:** starting files, the run folder, resume and the report in [docs/USAGE.md](https://github.com/luizbizzio/opencovering/blob/main/docs/USAGE.md).

## Check a covering

Never trust a covering only because the search wrote it. Check it with both verifiers for its t, in `verification/` of a release (`tests/verification/` in the repository):

```sh
python3 -I -B verification/verify.py V K T FILE --blocks N
python3 -I -B verification/check_pairs.py V K FILE      # t = 3
python3 -I -B verification/check_t2.py V K FILE         # t = 2
```

## Limits

- **A covering proves an upper bound only.** A search that finds nothing proves nothing: it does not show that a smaller covering does not exist.
- **Cells and processor:** t = 2 or 3, t < k < v < 128, k ≤ 32; t ≥ 4 is not supported in this version. x86-64 with AVX2 only.
- **The start matters most:** from random blocks the search is good for small cells; middle and large cells need a structured start (see [Search your own case](#search-your-own-case)).
- **Tested** on one computer (Intel Core Ultra 9 285H, Windows 11 and Ubuntu 26.04 in WSL 2) and on the runners of GitHub Actions (Windows Server 2022, Ubuntu 22.04 and 24.04): [tests/reference/README.md](https://github.com/luizbizzio/opencovering/blob/main/tests/reference/README.md).
- **Not tested:** macOS, ARM, a processor without AVX2, Linux systems older than Ubuntu 22.04; the speed of 1.0.0 was not measured.
- **After an end by force** events can appear twice in the log; stop with Ctrl+C.
- **More limits** in [docs/USAGE.md](https://github.com/luizbizzio/opencovering/blob/main/docs/USAGE.md), section 5.

## Build from source

With CMake: Visual Studio 2022 on Windows, GCC or Clang with Ninja on Linux. Commands and options: [docs/BUILD.md](https://github.com/luizbizzio/opencovering/blob/main/docs/BUILD.md). Tests: [tests/README.md](https://github.com/luizbizzio/opencovering/blob/main/tests/README.md). For AI tools and scripts: [AGENTS.md](https://github.com/luizbizzio/opencovering/blob/main/AGENTS.md).

## Credits

- **Author:** Luiz Bizzio.
- **The search** follows ideas of wls2 by W. van Staden, [covering-design-records](https://github.com/WynandVStaden/covering-design-records), MIT licence. No code of wls2 is used. The differences, and the other methods it uses, are listed in [ATTRIBUTION.md](ATTRIBUTION.md).
- **The verifiers** `verify.py` and `check_pairs.py`, and three starting files, come from [covering-designs](https://github.com/luizbizzio/covering-designs).

## AI assistance

Much of this program was written with AI coding tools, mainly Anthropic Claude, under the direction of the author. Only AI systems have reviewed it so far; see [ATTRIBUTION.md](ATTRIBUTION.md).

## Licence

Copyright (C) 2026 Luiz Bizzio. **OpenCovering is free software under the GNU General Public License, version 3 or any later version** ([LICENSE](LICENSE)), with one additional term under section 7(b): keep the author attribution. **There is no warranty.** Two verifiers are under MIT; three starting files and [CODE_OF_CONDUCT.md](https://github.com/luizbizzio/opencovering/blob/main/CODE_OF_CONDUCT.md) under CC BY 4.0; [NOTICE.md](NOTICE.md) lists them. The licence makes no claim on the coverings that you find. Contributions: [CONTRIBUTING.md](https://github.com/luizbizzio/opencovering/blob/main/CONTRIBUTING.md). Security: [SECURITY.md](https://github.com/luizbizzio/opencovering/blob/main/SECURITY.md).

## Citation

If you use OpenCovering, or publish a covering found with it, please cite it as given in [CITATION.cff](CITATION.cff).
