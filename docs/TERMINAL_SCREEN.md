# The screen, `bench` and `history.tsv`

A short guide to what `search` and `bench` show on a terminal, to the speed test, and to the file `history.tsv`. `opencovering_fast help` gives the same explanations in short form. Written with Anthropic Claude.

## 1. Option `--screen auto|live|plain`

- **`auto` (default):** the live screen if the output is a terminal that understands control sequences, and `TERM` is not `dumb`. Otherwise plain lines.
- **`plain`:** plain lines, also on a terminal: a progress line every `--report` seconds, one line for each covering, and at the end the result as one JSON line. Use it for scripts.
- **`live`:** the screen also when the output is not a terminal, for example into a file.

**Colour** only when the screen is drawn, and never if the variable `NO_COLOR` is set and not empty. Without colour the screen has the same text.

The option changes only the output. It does not change a move, the log or the checkpoint, and it may differ in a resume.

## 2. The live screen

The screen is drawn in place about once a second, in the alternate buffer of the terminal, as `top` does. Every line is cut to the width of the window. If the window is too low, the worker table shows as many rows as fit, always with the row of the best worker.

A real screen of version 1.0.0, copied as text in a window of 80 columns: C(18,7,3) from 42 random blocks with the target 32, 8 workers, 30 seconds, on Windows. It did not reach 32 in that time; the best covering had 33 blocks.

```text
OpenCovering 1.0.0  (C) 2026 Luiz Bizzio  GPL-3.0-or-later, no warranty
search C(18,7,3)                                                 00:51:51 local

target           32   lowest allowed 32   lower bound 31 (Schönheim)
best covering    33 blocks, worker 5, at 0.83 s   cover_18_7_3_33.txt
time             29.6 s of 30.0 s  [██████████████████████████████]  98%
swaps/s          5.38 M last 10 s   5.43 M average   8 workers
fewest uncovered 2 at 32 blocks, worker 6, 9.09 s ago
trend            ▃▆▃▆▄▅▅█▅▁▁▅▄▄▄▄▆▅▆▅▄▃▄▅   min 37 max 59   one sign per second

worker rule    size  uncovered     fewest  covering   swaps/s  restarts  * best
    0  c8        34         36      3 @32        33   672.4 k        88
    1  c8        32         62      3 @32        33   685.9 k        86
    2  c8        33         47      4 @32        33   687.3 k        82
    3  c8        32         55      4 @32        33   656.7 k        88
    4  c8        33         51      3 @32        33   700.6 k        79
    5* c8        34         42      4 @32        33   683.7 k        84
    6  c8        33         46      2 @32        33   632.6 k        85
    7  c8        33         51      4 @32        33   664.3 k        89

last events
   0.02 s  worker 7: covering with 37 blocks -> cover_18_7_3_37.txt
   0.04 s  worker 5: covering with 36 blocks -> cover_18_7_3_36.txt
   0.07 s  worker 6: covering with 35 blocks -> cover_18_7_3_35.txt
   0.11 s  worker 7: covering with 34 blocks -> cover_18_7_3_34.txt
   0.83 s  worker 5: covering with 33 blocks -> cover_18_7_3_33.txt

Ctrl+C stops the search. Every worker saves its state; --resume 1 continues.
```

| Line | Content |
|---|---|
| head | program, version, licence notice, the command and the cell, the local time |
| target | `--target`, `--lowest-target`, and the Schönheim lower bound, computed exactly with whole numbers |
| best covering | the smallest covering of this run, its worker, the time and the file; "none yet" if there is none. Green when there is colour |
| time | time of this session; with `--seconds` also the limit and a bar. No estimate of a remaining time |
| swaps/s | moves of all workers per second, over the last 10 seconds and on average over the session. In annealing it is called `steps/s`: a step is a proposal there, and most proposals are refused |
| fewest uncovered | over all workers: the fewest uncovered sets at the smallest number of blocks tried in this session, by whom, and how long ago it was reached |
| trend | the fewest uncovered sets now, one sign per second; `min` and `max` are its lowest and highest sign. `.:-=+*#%` without UTF-8 |
| worker table | one row for each worker, below |
| last events | the newest five messages: coverings, files written again, errors, a stop that was asked for. Shown only when there is one |
| last line | how to stop (Ctrl+C) and continue (`--resume 1`) |

**Columns of the worker table**

| Column | Meaning |
|---|---|
| worker | the number of the worker; `*` marks the best one (cyan with colour): the one with the smallest covering, or else with the fewest uncovered sets at the smallest size |
| rule | how the worker weighs the sets that are not covered yet (below) |
| size | how many blocks its present state has |
| uncovered | how many t-sets its present state leaves uncovered |
| fewest | the fewest uncovered sets of this worker since the start of the session, at the smallest size of the session, written `3 @32`: 3 sets at 32 blocks. Not since its last restart |
| covering | the smallest covering this worker has found; `-` if none |
| swaps/s | its moves per second over the last 10 seconds. A move swaps one point of one block. In annealing `steps/s`, proposals per second |
| restarts | how often it began again from a new state |

**Weight rules**

| Rule | Meaning |
|---|---|
| `c8`, `cN` | Weighted search: every uncovered set has a weight, which rises when the search is stuck, so that hard sets get attention. The weight is at most N. It rises only when no move improves (the default, `c8`) |
| `u1` | The same without a cap on the weights |
| `u0` | Without a cap, and the weights rise after every move |
| `nw` | No weights: every uncovered set counts the same |
| `fE`, `gE` | Like `u1` and `u0`, but older raises of the weights are partly forgotten, at the rate E |
| `sa` | Simulated annealing instead of the weighted search: a worse move is sometimes accepted, less often as the temperature falls |

**Never on the screen:** a probability, a chance of success, or an expected time to a covering. The search gives no basis for them.

## 3. After the screen

When the search ends, the screen is left and a short summary is printed: the result in words ("target reached", "time limit", "stopped by Ctrl+C" ...), the time and the average speed, the best covering with its file (or else the fewest uncovered sets and at how many blocks), the folder, and the last five messages; one line says how many earlier messages are not shown. The complete result is in `log.jsonl`; with `--screen plain`, or into a file or a pipe, it is printed as a JSON line instead.

**A search that reaches its target** on a terminal ends with a block that gives the cell, the blocks, the time, the full path of the covering file, the commands of the two verifiers for its t, and a reminder to compare the value with the [Covering Repository](https://coveringrepository.com/) before calling it a record.

## 4. The workers are not slowed down

- **Each worker publishes eight numbers** (steps, blocks, uncovered, fewest at this size, smallest covering, smallest size tried, fewest there, restarts) into a block of its own, 64 bytes, aligned to a cache line, with relaxed atomic stores. It does this where it already reads the clock: every 256 moves, in annealing every 65,536 proposals, and once at the beginning and at the end of a session. It draws no random number, holds no lock and waits for nothing.
- **Only the main thread draws.** It reads the numbers, builds the frame and writes it once a second. If the terminal is slow, only the main thread waits.
- **Messages of the workers** (a covering, a file written again) go to a list under a small lock of their own.
- **The 64 bytes per worker are always written,** with and without the screen, so both run the same code in the workers.

## 5. Command `bench`

```text
opencovering_fast bench [--threads N] [--dir FOLDER] [--screen auto|live|plain] [--scale 1]
```

- **What it searches:** C(64,16,3) with 83 blocks. Its Schönheim bound is 84, and 84 is also its known value, so **no covering is possible**: every worker works at the same size for the whole time.
- **Two parts of 30 seconds each,** all other options at their defaults:
  - a random start of 83 blocks, made by the program from seed 1;
  - a start close to a covering: the 84 planes of the affine space AG(3,4), each with 16 of the 64 points, without the last one, which leaves 480 triples uncovered. The program builds the planes itself and writes them into the bench folder as `start_ag34_83.txt`.
- **`--scale 1`:** after the two parts, the random start with 1, 2, 4, 8 ... workers up to `--threads`, 10 seconds each, and a table of the gain over one worker.
- **`--threads`:** the number of workers; default all hardware threads.
- **The result** is one line for each part, and one JSON line with the same numbers: swaps per second (moves of all workers divided by the time of the search); processor name, workers, hardware threads; program, version, variant and the hash of the program file.
- **The run folder** is a new folder in the temporary folder, or `--dir`, which must be new. It is kept, and its path is printed.

A bench measures one computer at one moment. Equal runs of the same program can differ by several percent.

## 6. `history.tsv`

Every search writes `history.tsv` into its run folder, also with `--screen plain`, and so does each part of `bench`.

- **Who writes it:** only the main thread. It reads the same numbers as the screen, so no worker waits and no move changes.
- **Columns:** `time` (seconds of the run, three decimals), `worker`, `size`, `uncovered`, `fewest`, `fewest_size`, `steps`, `restarts`. `fewest` and `fewest_size` are the numbers of the column `fewest` of the screen; `steps` counts moves, in annealing proposals. `-`: not known yet.
- **How often:** one row per worker every second in the first minute of the run, then every 10 seconds, and once at the end of the session.
- **Limit:** 64 MiB. Then a line beginning with `#` says so, and no row is added.
- **A failed write:** the file is closed, one message says so, and the search goes on. A file that is not a regular file with one name (a hard link) is not written at all, with a message. A last row cut off by a crash stays a line of its own.
- **Resume:** appends a line `# resumed`; the time goes on from the time of the run before.

`tools/report.py` reads `log.jsonl` and `history.tsv` of one or more run folders and writes a Markdown report, or with `--html` one HTML file with charts: settings, result, the saved coverings, the fewest uncovered sets and the speed over time, restarts, time without progress, and a table by weight rule. It opens the run folders only for reading, refuses an output file that exists or lies in a run folder, states how many runs and distinct seeds it has, and never calls a rule better.
