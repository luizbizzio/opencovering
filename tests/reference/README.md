# Stored results

## Files that the tests read

| Folder | Content | Read by |
|---|---|---|
| `n3/` | Compared fields of 50 search runs and 2 self-tests of an earlier audit of the engine | The driver, parts `check`, `e` and `g` |
| `step1/` | Compared fields of 21 further configurations, from the original engine | The driver, part `g` |
| `step7/` | Second references of two runs whose moves changed on purpose (ages of blocks after a new start) | The driver, part `g` |
| `stage6/identity6.json` | Identity of the original engine | The driver, part `e` |
| `portable/fixed_runs.json` | Eight fixed runs with one worker, made on Windows with MSVC | `tests/portable/portable_tests.py` |

These files are program output of test runs. Their text is unchanged.

## Tests of version 1.0.0

On 2026-12-28 in the private archive of the program, on commit `a898123` ([docs/HISTORY.md](../../docs/HISTORY.md)). Its program sources are not those of this repository: the corrections after the AI review of 2026-12-29 and the help texts of the release changed them later. The tests of this repository were run again on the present sources, see the next section. No human review.

| Test | Windows 11, Intel Core Ultra 9 285H, MSVC 19.44 | Ubuntu 26.04 in WSL 2, same computer, GCC 15.2 | Same, Clang 21.1 |
|---|---|---|---|
| The driver, scope `full` | passed | passed | passed |
| The portable tests | 0 failed, 16 passed | 0 failed, 20 passed | 0 failed, 20 passed |
| Tests of the development steps and of the corrections after the AI reviews (31 groups); not in this repository | 0 failed | not run | not run |
| Comparison of moves and of the live screen with version 0.1.0; not in this repository | 0 problems | not run | not run |

**GitHub Actions,** same sources, 2026-12-28: Windows Server 2022 (MSVC) and Ubuntu 24.04 (GCC 13.3, Clang 18.1), on AMD EPYC and Intel Xeon processors. The portable tests passed, the driver with scope `e` passed on Linux, and the eight fixed runs were equal on all computers, weighted search and annealing.

**Not tested:** a processor without AVX2 (the message was only simulated), Linux distributions older than Ubuntu 22.04, macOS, ARM, and the speed of the 1.0.0 programs.

## Tests of the present sources

On 2026-12-29, on the program sources of this repository (`source_tree_hash` `04a41281…`, archive commit `22f6a16`), on the computer named above. No human review.

| Test | Windows 11, MSVC 19.44 | Ubuntu 26.04 in WSL 2, GCC 15.2 | Same, Clang 21.1 |
|---|---|---|---|
| The driver, scope `full` | passed | passed | passed |
| The portable tests | 0 failed, 43 passed, 9 skipped | 0 failed, 51 passed, 9 skipped | 0 failed, 51 passed, 9 skipped |
| The commands of the README, from release files packed on this computer | passed | passed (GCC build) | not run |

On Windows also the tests of the development steps (31 groups), a review group of the driver and three screen tests: all passed. One group, 6b, failed once while the other groups ran at the same time (one worker had not moved before the stop) and passed when it ran alone. GitHub Actions on archive commit `22f6a16`: the workflows `tests` (Windows Server 2022 and Ubuntu 24.04) and `release-files` passed; `release-files` built the release files on Windows Server 2022 and Ubuntu 22.04 and tested the unpacked Linux files on Ubuntu 22.04, 24.04 and 26.04.

The reports of these tests, of the development steps and of the earlier versions stay in the private archive.
