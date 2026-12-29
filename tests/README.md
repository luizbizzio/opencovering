# Tests

Three kinds of tests check OpenCovering. Each starts the program, so each needs a new work folder outside the repository. They read nothing outside the repository and the build folder, and they delete or overwrite nothing outside the work folder. All are written in Python 3 with the standard library only; the driver also needs the C++ tools.

| Test | Systems | Time on the author's computer (16 logical processors) |
|---|---|---|
| The verifiers on a covering | any | seconds |
| `portable/portable_tests.py` | Windows and Linux | about 3 minutes |
| The driver `regression/run_tests.py`, scope `full` | Windows and Linux | about 7 minutes |

The workflow `.github/workflows/tests.yml` runs the portable tests on Windows and Linux, the driver with scope `e` on Linux, and compares the fixed runs of all systems.

## The verifiers

`verification/verify.py` (any t), `verification/check_pairs.py` (t = 3) and `verification/check_t2.py` (t = 2) check a covering file. They share no code with the search or with each other. Commands: [README.md](../README.md#check-a-covering).

## The portable tests

```text
python -I -B tests/portable/portable_tests.py --build <BUILD> --work <WORK> --go
```

`<BUILD>` holds the two programs. Each group runs with the plain and the optimized program:

| Group | What it checks |
|---|---|
| `same` | Eight fixed runs with one worker and `--max-steps` (weighted search with four rules, annealing for t = 2 and t = 3) give the trajectory hash, steps and files stored in `reference/portable/fixed_runs.json`, made on Windows with MSVC |
| `selftest` | The self-test of the program |
| `resume` | A run stopped by a signal (Ctrl+Break on Windows, SIGINT or SIGTERM on Linux) and resumed ends exactly as the run without a break |
| `damaged` | A damaged, cut or empty checkpoint, and a damaged input file, are refused; nothing is changed but the log, which gets one error event that names the reason |
| `lock` | A second start in a folder in use, and a lock held by another process, are refused |
| `verify` | Both verifiers accept the coverings and refuse a covering with a block missing or a wrong point |
| `readme` | The two examples of the README, with their commands, and both verifiers on their coverings. They use the optimized program; the plain one shows this test as skipped |
| `commands` | `help`, `--help`, `-h` and `--version` end with exit code 0, an unknown command with 1; a resume with another `--start` names the option; a `--dir` that is a file is refused as such |
| `time` | `--seconds` holds while one covering follows another without a move, and a run stopped there and resumed gives the same moves and coverings as a run without a break |
| `names` | A folder name in UTF-8; on Linux also an argument that is not UTF-8, which must be refused |
| `screen` | Linux only: the live screen in a pseudo terminal, and the message of a reached target |
| `review` | One test for each defect corrected after the review of 1.0.0 (2026-12-29): second names (hard links) of the log and the history, options too large for a checkpoint (Linux), cut last lines, empty or unused starting files, a checkpoint above 1 GiB, the numbers of `profile`, verifiers that never write over a file, impossible values of the start generator, six kinds of report, and the verifier commands that the program prints (Linux). Each failed with the programs and tools of before the correction |

The result of `same` is written to `<WORK>/fixed_runs_found.json`; `portable/compare_systems.py` compares such files of several systems.

## The driver

```text
python -I -B tests/regression/run_tests.py --work <WORK> --part prepare --stage s3 --scope full --go
python -I -B tests/regression/run_tests.py --work <WORK> --part <PART> --go
```

Run the parts in this order, each once: `prepare`, `check`, `units`, `e`, `g`, `refused`, `verify`, `report`. On Windows run them in the x64 prompt of the Microsoft C++ tools; on Linux they need CMake, Ninja and GCC, or Clang with `OPENCOVERING_TEST_COMPILER=clang++`. Use `--stage s3` for this version (`s2` for the commit before the corrections of the review); the other values belong to the history of the program. With `--scope e` only `prepare`, `check`, `e`, `verify` and `report` run.

| Part | What it does |
|---|---|
| `prepare` | Exports the last commit into `<WORK>`, builds the program, the unit tests and two copies with one deliberately changed line in a move |
| `check` | Checks the list `regression/runs.tsv`: 128 program starts with their full commands, targets and starting files |
| `units` | The unit tests U1 to U5 (below), then U1 with the first changed copy, which must fail |
| `e` | Configurations of an earlier audit of the engine and the self-test, compared with the stored results in `reference/n3/`; then one run of the second changed copy, which must differ |
| `g` | Further configurations: rare options, resumes, ages of blocks, compared with `reference/step1/` and `reference/step7/` |
| `refused` | Commands that must be refused |
| `verify` | Every covering file of all runs, with two verifiers |
| `report` | The result and its tables, in `<WORK>/report` |

**Rules:** it works only from a commit without changes, and the engine files in `<WORK>` must be those of this commit. The first difference, error or unexpected covering stops the work; there is no second attempt in one `<WORK>`. Limits: 300 s for each program, 30 min in total, four programs at the same time. With several workers the number of different coverings it reports changes from run to run. A pass on Linux means the same moves, logs and coverings as the references made on Windows.

`python -I -B tests/regression/commands.py` only checks the list of runs. It starts nothing.

**Unit tests** (`engine/`, built by `CMakeLists.txt`):

| Test | Question |
|---|---|
| U1 | Is the gain by which the search chooses a move equal to an independent count with the same weights? |
| U2 | Are all counts right at the limits v = 127 and k = 32? Part (a) is a synthetic test below a proven lower bound: its 12 blocks can never be a covering |
| U3 | Do the rarely used rules do what they say: frozen blocks, locked points, scores for dropping a block, kept and halved weights, ages of blocks? |
| U4 | A start by point deletion from a parent in which the drawn point lies in every block, built with the checked C++ library: it must end normally |
| U5 | A checkpoint written with `--w0 1` and loaded with `--w0 4` must be refused |

`known_defects.tsv` lists defects of the original engine that U3 to U5 showed, and the version that corrected them; the driver compares its findings with it. A test that did nothing it should show is reported as "not informative", not as a pass.

## Validation of a version

A version may be called tested here only if, with the program of its commit, on Windows and on Linux:

1. the driver passes with scope `full`;
2. the portable tests pass with both programs;
3. the fixed runs of all systems are equal (`portable/compare_systems.py`).

**More tests ran on version 1.0.0** in the private archive of the program, on the same program sources ([docs/HISTORY.md](../docs/HISTORY.md)): tests of each development step (files in use, forced ends, every damaged checkpoint, threads, stops, ages of blocks), tests of the corrections after the AI reviews, and a comparison of the moves and the live screen with version 0.1.0. They need program files of earlier versions, which are not public, so they are not part of this repository. Their results are summarised in [reference/README.md](reference/README.md).

**AI assistance:** these tests were written with Anthropic Claude. No human review.
