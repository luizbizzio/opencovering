# Instructions for AI tools

How an AI coding tool, or any script, builds OpenCovering, runs it, stops and resumes it, reads its results and checks a covering. People can read [README.md](README.md) first.

## Rules

- **Always use `--screen plain`.** The live screen is for people. With `--screen plain` the program prints simple progress lines and, at the end, one JSON result line, as it does into a file or a pipe.
- **Always check a covering with the separate verifiers** before you report it. A file written by the search is not a proof (section 5).
- **Every search needs `--lowest-target`:** the smallest number of blocks that the person who asked accepts. Do not guess it; ask.
- **Use a separate, new, empty folder for every new search** (`--dir`). A new start in a folder that holds a log is refused. The program treats its own temporary names there (`worker_<n>.ckpt.tmp`, `cover_*.txt.tmp` and other names that end in `.tmp`) as disposable and deletes them; put no other files in the folder. Never delete or overwrite the files of a run: they are the only record.
- **Report results as they are,** with the command, the seed, the exit code and the verifier output. A covering proves an upper bound only. A search that finds nothing proves nothing.
- **Claims about a covering:** before you call one new or a record, compare it with the live values of the [Covering Repository](https://coveringrepository.com/) on that day, and let the person decide.
- **Do not change the moves of the search without saying so.** The same version, input, options and seed with one worker and `--max-steps` must give the same result.

## 1. Build

From the folder of the repository, into a new folder outside it. Windows, in the x64 prompt of the Microsoft C++ tools (Visual Studio 2022); Linux (x86-64) with GCC or Clang, CMake and Ninja:

```text
cmake -S . -B <BUILD> -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release        (Windows)
cmake -S . -B <BUILD> -G Ninja -DCMAKE_BUILD_TYPE=Release                    (Linux)
cmake --build <BUILD>
```

This gives `opencovering` (plain) and `opencovering_fast` (optimized), with `.exe` on Windows. The release files hold the same two programs. The processor needs AVX2; without it the program prints the missing instructions and ends with exit code 1. Details: [docs/BUILD.md](docs/BUILD.md). They make the same moves and write the same coverings, but their trajectory hashes differ, because the optimized variant records a bulk load of blocks as one mark (`OPT_BULK`, see [docs/BUILD.md](docs/BUILD.md)). Compare hashes only within one variant. Use the optimized one for searches. `opencovering help` lists every option with its default and range.

## 2. Run

```text
<BUILD>/opencovering_fast search --v V --k K --t T --target B --lowest-target N --dir <NEW FOLDER> --screen plain [options]
```

- **Starts:**
  - `--child FILE`: a covering or a set of blocks on V points;
  - `--init random --start S`: S random blocks;
  - `--parent FILE`: a covering on V+1 points, with `--init pad`, `greedy` or `exact`.
- **Common options:**
  - `--threads N`: independent workers, default 1;
  - `--seconds S`: a time limit;
  - `--max-steps M`: a step limit per worker;
  - `--seed X`;
  - `--report R`: seconds between progress lines.
- **Exit codes:** 0 target reached, 3 ended without reaching it (time, steps or a stop), 4 a covering below `--lowest-target` was found and kept, 1 error. The error text is on the error output and in the log.

## 3. Stop and resume

- **Stop:** send Ctrl+C; on Windows also CTRL_BREAK_EVENT to a process started in its own process group, on Linux also SIGTERM. Every worker saves its state, and the program ends with exit code 3 and stop reason `signal`. Do not end the process by force: then events after the last saved state can appear twice, and a covering that was not yet written can be lost.
- **Resume:** the same command with `--resume 1`, in the same folder.
  - **What may differ:** only `--max-steps`, `--seconds`, `--report`, `--checkpoint`, `--priority`, `--audit`, `--dir` and `--screen`.
  - **What is refused:** another program version, other input files, or another value of an option that can change a move.

## 4. Read the results

In the run folder:

| File | Content |
|---|---|
| `cover_V_K_T_N.txt` | A covering with N blocks: one block per line, points 1 to V, separated by spaces |
| `near_V_K_T_N_w<worker>_u<U>.txt` | A state with N blocks that leaves U t-subsets uncovered. Not a covering |
| `log.jsonl` | One JSON object per line. The last object with `"event":"result"` has `smallest_cover`, `stop_reason`, the steps of every worker and `traj_hash_per_worker` |
| `worker_<n>.ckpt` | The saved state of each worker, for a resume. Binary; keep it |
| `history.tsv` | Tab-separated: time, worker, size, uncovered, fewest, fewest_size, steps, restarts; every second in the first minute, then every 10 seconds. Lines that begin with `#` are notes |

**Read the result from `log.jsonl`, not from the screen.** Into a file or a pipe the last output line is the same JSON result. On a terminal a search that reached its target prints a block after it, with the file and the verifier commands; do not parse that block.

**A report for people:** `python -I -B tools/report.py <FOLDER> [...] --out <NEW FILE>.md`, or `--html --out <NEW FILE>.html` for one HTML file with charts. It reads only. Do not draw conclusions about weight rules from a few runs.

## 5. Check every covering

```text
python -I -B tests/verification/verify.py V K T FILE --blocks N
python -I -B tests/verification/check_pairs.py V K FILE      (t = 3)
python -I -B tests/verification/check_t2.py V K FILE         (t = 2)
```

**A covering is accepted only if both programs for its t accept it with the expected number of blocks.**
- **`verify.py`** prints `VALID: (V,K,T) covering with N blocks`.
- **`check_pairs.py`** prints `COVERING: (V,K,3) with N blocks`.
- **Independence:** they share no code with the search or with each other.
- **If they disagree, or one fails, report that.** Do not report the covering as valid.

## 6. Tests

`tests/README.md` describes the tests, which start the program and need a new work folder outside the repository. A change of `src/` needs the tests of section "Validation of a version" in [tests/README.md](tests/README.md): the driver and the portable tests, on Windows and Linux.

## 7. Speed

`opencovering_fast bench --screen plain` measures moves (swaps) per second on a fixed cell that cannot give a covering, in about one minute. `--scale 1` adds a table for 1, 2, 4 ... workers. Compare speeds only on the same computer, with several runs in alternating order.
