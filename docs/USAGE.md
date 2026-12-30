# Using OpenCovering

The details behind the short sections of the [README](../README.md). `opencovering_fast help` lists every option with its default and range. Written with Anthropic Claude.

## 1. A search

```text
opencovering_fast search --v V --k K --t T --target B --lowest-target N --dir NEW_FOLDER [start] [--threads W] [--seconds S]
```

- **Cells:** t = 2 or 3, and t < k < v < 128, k ≤ 32. t ≥ 4 is not supported in this version.
- **The start matters most.** From random blocks the program is good for small cells, such as the two examples of the README. For middle and large cells use a structured start, as was done for the 17 coverings ([RECORDS_BY_ENGINE.md](RECORDS_BY_ENGINE.md)). In a test (8 workers, 10 minutes, two seeds for each cell), random blocks at 1.5 times the published value gave no covering at all for C(38,11,3), C(57,13,3) and C(65,15,3); the published coverings of these cells, with 71, 136 and 132 blocks, were found by searches from structured starts. A start for t = 3 can be made with `starts/make_starts.py`, which is in the repository and in the release packages (needs numpy and numba; how to choose the values: [starts/README.md](../starts/README.md)), for example `python3 -X utf8 -B starts/make_starts.py 4 38 11 0 demo 1 50 starts38`, which writes `starts38/start_0.txt`, a covering C(38,11,3) with 85 blocks from the planes of PG(3,4), and then `--child starts38/start_0.txt`. The release packages hold one such start, `data/seed_57_13.txt`.
- **A new folder for each search** (`--dir`). A new start in a folder that holds a log is refused, and so is a `--dir` that names a file. The program deletes its own temporary names in the folder (`worker_<n>.ckpt.tmp`, `cover_*.txt.tmp` and other names that end in `.tmp`), so keep no other files in it.
- **Start from random blocks:** `--init random --start S` begins with S random blocks. Without `--start` it begins at the target. A start a few blocks above the target is usually reached quickly, and the search then goes down block by block. From many more blocks than needed, the first part is a quick series of coverings, one block fewer each time.
- **Start from a file:** `--child FILE`, one block per line, points 1 to V separated by spaces; it may be a covering or an incomplete set of blocks. The search begins one block below the file, unless `--start` says otherwise. `--parent FILE` with `--init pad`, `greedy` or `exact` starts from a covering on V+1 points: one point is deleted.
- **`--target B`:** the search stops when it has a covering with B blocks. Choose a value that you want to reach, for example one below the value on the [Covering Repository](https://coveringrepository.com/).
- **`--lowest-target N`** (required, at most B): the smallest number of blocks that you accept. A covering below it is kept, stops all workers and ends the program with exit code 4, so that an unexpected result is looked at before anything else. Usually N = B.
- **`--threads W`:** W independent workers, each with its own random numbers. Up to the number of processor threads is useful. `--seconds S` limits the time of the session, `--max-steps M` the steps of each worker, `--seed X` fixes the random numbers.
- **Weight rules:** by default every worker uses the rule `c8` (weights on the uncovered sets, at most 8). When it gets stuck, `--portfolio c8,u1` is worth trying: the workers alternate between the two rules, so use at least 2 threads. In short tests by the author on a few cells it did better than the default; this is not shown in general. The rules are explained in [TERMINAL_SCREEN.md](TERMINAL_SCREEN.md), section 2.
- **Symmetric coverings:** highly symmetric coverings, such as C(22,6,3) = 77 or C(57,8,2) = 57, are usually not found by this kind of search.
- **Repeatable:** the same program, input, options and seed, with one worker and `--max-steps`, give the same moves and the same coverings. With several workers, or with a time limit, the order of events and the end depend on the computer.

**Exit codes:** 0 the target was reached; 3 it ended without reaching it (time, steps or a stop); 4 a covering below `--lowest-target` was found and kept; 1 an error, explained on the error output and in the log. `help`, `--help` and `-h` print the help; `--version` prints the name and the version.

## 2. The run folder

| File | Content |
|---|---|
| `cover_V_K_T_N.txt` | A covering with N blocks, one block per line, points numbered from 1, each block once. One file for each new smallest covering of the run. When another worker finds a covering of a size that already has a file, `log.jsonl` records the event with `"file": null` |
| `log.jsonl` | One JSON object per line: every option, the hashes of the input files, every covering, every stop and the result |
| `worker_<n>.ckpt` | The saved state of worker n, for a resume ([CHECKPOINT_FORMAT.md](CHECKPOINT_FORMAT.md)) |
| `history.tsv` | The numbers of every worker over time ([TERMINAL_SCREEN.md](TERMINAL_SCREEN.md), section 6) |
| `near_*.txt` | The best incomplete state of a session, written at its end |

**What to do with a covering:** check it with both verifiers for its t. Compare it with the live values of the Covering Repository on that day. Whether to submit it is your decision; the licence makes no claim on it.

## 3. Stop and resume

- **Stop:** Ctrl+C. Every worker saves its state, and the program ends with exit code 3. Do not end the process by force: then events after the last saved state can appear twice in the log, and a covering that was not yet written can be lost.
- **Resume:** the same command with `--resume 1`, in the same folder. Only `--max-steps`, `--seconds`, `--report`, `--checkpoint`, `--priority`, `--audit`, `--dir` and `--screen` may differ. Another program version, other input files or another value of an option that can change a move is refused, and the message names the option.
- A stop by Ctrl+C or by the time limit can come between two coverings. Then the next covering is kept in the saved state, gets a file if it is smaller than the coverings reported before, and is named by the event `cover_at_stop`; the resume reports it as a run without a break does.
- Details: [RESUME_AND_STOP.md](RESUME_AND_STOP.md) and [CHECKPOINT_FORMAT.md](CHECKPOINT_FORMAT.md).

## 4. Report and speed test

- `python3 -I -B tools/report.py FOLDER [FOLDER ...] --out report.md` writes a Markdown report of one or more run folders; with `--html --out report.html` one HTML file with charts, without script or network. It only reads the folders. It never calls a weight rule better: a few runs of a random search cannot show that.
- `opencovering_fast bench` takes about a minute. It searches C(64,16,3) with 83 blocks, below its proven lower bound 84, so it cannot find a covering ([TERMINAL_SCREEN.md](TERMINAL_SCREEN.md), section 5).

## 5. Further limits

- **Defects:** an audit of the engine recorded its defects, and the known ones were corrected and tested. That is no proof that none is left.
- **After an end by force** events can appear twice in the log.
- **A covering that cannot be written to a file** stays in the saved state; keep the checkpoints. No command takes a covering out of a single checkpoint.
- **`--tie-age 1`** does not always prefer the block that was changed longest ago: section 5 of [RESUME_AND_STOP.md](RESUME_AND_STOP.md).
- **Five options are refused,** because they have no effect: `--exact-r`, `--exact-tries`, `--exact-nodes`, `--exact-max-unc` and `--shrink-tries`.
- **Comments in the source** name experiments of its history, such as `stage 5`; the first lines of `src/main.cpp` explain them.
- **Processor only;** x86-64 with AVX2 and the other instructions of the level x86-64-v3. Without them the program names what is missing and stops.
- **Not tested:** macOS; ARM processors; a processor without AVX2 (the message was only simulated); Linux systems older than Ubuntu 22.04 or with another C library; a full disk, a loss of power, a real lack of memory. The speed of the 1.0.0 programs was not measured.
