# Checkpoint format 2

Every worker of a search saves its state in `worker_<n>.ckpt` in the run folder, and keeps the state before it as `worker_<n>.ckpt.previous`. A resume (`--resume 1`) reads these files and continues the search with the same moves as a run without a break. This document describes the file and the checks that the program makes when it reads one. Written with Anthropic Claude; reviewed by AI systems only, not by a person.

**Two layers.** A checksum finds accidental damage. After it, a check of the meaning of every field finds a wrong file with a right checksum. No structure of the search is built before both have passed.

---

## 1. Fields

### 1.1 Rules for all values

- Little endian, no padding, no field left out. IEEE 754 for `f32` and `f64`.
- `text`: `u64` length in bytes, then UTF-8 without a zero at the end. Lines end with LF.
- `list of X`: `u64` number of entries, then the entries.
- A switch is one byte, 0 or 1. Every other value is refused.
- `f32` and `f64`: a value that is not finite is refused.
- **A length is compared with its limit and with the bytes that are left before memory is reserved.**

### 1.2 The file

| # | Part | Type | Limit and check |
|---:|---|---|---|
| 1 | Identifier | 8 bytes | `COVSCKPT` |
| 2 | Format number | `u32` | 2. A higher number: "written by a newer program". 1: "written by an earlier program", see section 7 |
| 3 | Length of the file | `u64` | Equal to the real length; at most 2^30 |
| 4 | Identity | text | Section 3; at most 64 KiB |
| 5 | Configuration | text | Section 2; at most 1 MiB |
| 6 | Session | text | Information only, never compared; at most 1 MiB |
| 7 | State | fields of 1.3 | Section 1.4 |
| 8 | SHA-256 | 32 bytes | Of everything before it. It is the last thing in the file |

**Configuration** and **identity** are lines `name=value` in a fixed order. They are compared line by line, so the message can name the first difference and both values.

- Whole numbers in decimal digits. Decimal numbers in the shortest text that gives the same `f64` back. A value that is off: `none`.
- The **effective** value is written, not the text of the command. `--stall 200000` and a missing `--stall` are equal.
- An input file is one line for each file, in the order of the command: size and SHA-256, for example `child=3981 5f0c…`. The path is not part of it, so a file may move. Test programs without input files write `content` and the SHA-256 of the blocks instead.

**Session:** the options that may differ, the paths of the input files, the number of this session, UTC time, commit and its state, SHA-256 of the program file, name and version of the mathematical library (3.1).

### 1.3 State

In this order.

| # | Name | Type | Meaning |
|---:|---|---|---|
| 1 | `worker` | `i32` | Number of the worker |
| 2 | `sessions` | `u32` | Sessions so far, this one included |
| 3 | `cap` | `i32` | Places for blocks |
| 4 | `b` | `i32` | Blocks now |
| 5 | `rng` | 4 `u64` | State of the random numbers |
| 6 | `step` | `u64` | Moves or proposals |
| 7 | `accepted` | `u64` | Accepted ones |
| 8 | `lastImprove` | `u64` | Step of the last new best |
| 9 | `restarts` | `u64` | |
| 10 | `cycle` | `u64` | Step at which the cooling cycle began |
| 11 | `usedSeconds` | `f64` | Time of all sessions; not compared |
| 12 | `solved` | `i32` | Blocks of the smallest covering of this worker; 2^30: none |
| 13 | `best` | `i32` | Fewest uncovered sets at this size |
| 14 | `aim` | `i32` | Size that is being tried |
| 15 | `overallSize` | `i32` | Smallest size tried |
| 16 | `overall` | `i32` | Fewest uncovered sets there |
| 17 | `lineage` | list of `u8` | Last covering of this descent, k bytes for each block |
| 18 | `eliteCover` | list of `u8` | **Smallest covering of this worker**, `solved` blocks |
| 19 | `eliteHash` | 32 bytes | SHA-256 of the text of that covering, as it stands in its file; zeros: none |
| 20 | `frozenMasks` | list of 2 `u64` | Blocks that were chosen as frozen, as sets of points |
| 21 | `frozen` | list of `u64` | **Bitmap of the frozen places.** Bit i of word i / 64. (`cap` + 63) / 64 words |
| 22 | `frozenStalls` | `i32` | |
| 23 | `bestPts` | list of `u8` | Blocks that gave `best` |
| 24 | `tabu` | list of `u64` | For each place and point: closed until this step |
| 25 | `pts` | list of `u8` | Blocks now, 32 bytes for each place |
| 26 | `unc` | list of `u32` | Uncovered sets, **in their order**: it decides later moves |
| 27 | `weights` | list of `i32` | Weight of each set |
| 28 | `useWeights`, `localMin` | 2 switches | Rule of this worker |
| 29 | `wcap` | `i32` | Rule of this worker |
| 30 | `forgetEps` | `f64` | Rule of this worker; −1: off |
| 31 | `delta` | `f64` | Present raise |
| 32 | `rescales`, `abandons` | 2 `u64` | |
| 33 | `attemptStart` | `u64` | Step at which the attempt began |
| 34 | `uRef` | `i64` | Uncovered sets at that moment |
| 35 | `nwPhase` | switch | First phase without weights |
| 36 | `phaseSwitchStep` | `u64` | Step at which it ended |
| 37 | `stamp` | list of `u64` | Step of the last change of each block |
| 38 | `th` | `u64` | Fingerprint of the moves |
| 39 | `groupLeft` | `i32` | Proposals left in the open group of annealing; 0: none open |
| 40 | `groupTemperature` | `f32` | Its temperature; 0 if none is open |
| 41 | `numerics` | 32 bytes | Annealing: fingerprint of the numerical results (3.1). Otherwise zeros |
| 42 | `uncSum`, `uncN` | 2 `u64` | Sum and number of the samples of uncovered sets |
| 43 | `pairEvals`, `uncEvals` | 2 `u64` | How the gains were added up |
| 44 | `halvings` | `u64` | Number of times all weights were halved |

`v`, `k`, `t` and the seed are in the configuration.

**Not stored, because it is computed from other fields:** masks, owners, counts, losses, point lists, list of heavy sets, locked points.

### 1.4 Checks of the state

N is the number of t-sets, S the row length (v rounded up to a multiple of 16). `cap` is computed from the configuration, so all lengths of fixed tables are known before reading.

| Field | Accepted only if |
|---|---|
| `worker` | the number in the file name |
| `sessions` | 1 to 2^32 − 2. The largest number is refused with "another session cannot be counted" |
| `cap` | equal to the computed value |
| `b` | 1 to `cap` |
| `rng` | not all four words zero |
| `lastImprove`, `cycle`, `attemptStart`, `phaseSwitchStep` | at most `step` |
| `lastImprove` | at least `cycle` |
| `accepted` | at most `step` |
| `restarts`, `rescales`, `abandons` | no limit is checked. A wrong value changes a report, not a move |
| `usedSeconds` | 0 or more |
| `pts` | `cap` × 32 bytes. In rows below `b`: k points, rising, below v, then zeros. Other rows: zeros |
| `unc` | at most N entries, each below N, none twice. **Equal, as a set, to the sets found uncovered by a count from `pts`** |
| `weights` | N entries. At least `w0`, below `wcap` of this worker; all equal to `w0` if the worker uses no weights or anneals. `wcap` is at most 2^20, which also keeps the sum of a loss below 2^31 |
| `tabu` | `cap` × S entries, at most `step` + tenure + 3. Rows from `b` on: zeros. With annealing: all zero |
| `stamp` | `cap` entries, at most `step`. Without `--tie-age`: all zero |
| `bestPts` | `b` blocks, each as in `pts`. **A count gives exactly `best` uncovered sets.** If `best` is 0: the same blocks as in `pts`, in the same places |
| `solved`, `eliteCover`, `eliteHash` | Either 2^30, empty, zeros; or `solved` different blocks in rising order, **a count gives 0 uncovered sets**, and the hash is right |
| `lineage` | Empty, or different blocks in rising order that cover everything, `aim` + 1 of them. Then `solved` is not 2^30 and not above the number of these blocks |
| `frozenMasks` | Rising, none twice, k points below v each. Empty without `--freeze`. **A mask may have no place,** and a free block may be equal to a frozen one |
| `frozen` | (`cap` + 63) / 64 words. No bit from `b` on. The block of every frozen place is in `frozenMasks`. **At least one place is free,** except with `--algo sa --kick 0` |
| `frozenStalls` | 0 to `--freeze-stalls` |
| State with uncovered sets | `aim` = `b`, and `aim` at least the target; `best` at least 1; `overallSize` ≤ `aim`, and if equal, `overall` ≤ `best`; `overall` at least 1; `solved` is 2^30 or above the target |
| `overallSize`, `overall` | `--target` to `cap`; 0 to N |
| State without uncovered sets | `groupLeft` = 0 |
| `useWeights`, `localMin`, `wcap`, `forgetEps` | equal to the rule that the configuration gives this worker |
| `delta` | at least 1, below 4,096; 1 if no forgetting rate is set |
| `uRef` | 0 to N |
| `nwPhase` | 0 if the options name no first phase; if 1, `phaseSwitchStep` = 0 |
| `groupLeft`, `groupTemperature` | Section 4 |
| `numerics` | Annealing: equal to the fingerprint of this program on this computer. Otherwise zeros |
| `uncN` | Local search: equal to `step`. Annealing: at most `step`, and at least `step` / 1,024, rounded up |
| `uncSum` | `uncN` to `uncN` × N. Not checked if `uncN` × N does not fit into 64 bits, because the sum itself can then have passed 2^64 |
| Annealing, open state | `step` − `cycle` − m is not negative and a multiple of 1,024, and below `--stall` if `--stall` is above 0. m is the number of proposals already made in the open group: 1,024 − `groupLeft`, or 0 if no group is open |
| End of the state | exactly where the checksum begins |

After the structures are built, the full audit of the state runs.

A refusal names the field: "checkpoint field <name>: <reason>".

**What no check can find.** With a new, right checksum, another *possible* value is accepted: another random state, another closed step inside the limit, another order of `unc`, another weight inside the range, another fingerprint. Such a file starts another search, but **not a false result**: every covering is counted again before it is reported. SHA-256 here protects against accidents, not against a person who wants to deceive.

### 1.5 Why a right file is not refused

Lengths, `cap`, `worker`, `eliteHash`, the rule of the worker and the end of the state are definitions of the file. `numerics` is a comparison of two computations. Every other rule is a statement about the search: a state that the program saves always obeys it. Each of these rules was proven by reading the code, and the rules were tested on every state that the tests save. A rule that could not be proven is not in the table. The written proofs, with the line numbers of the version for which they were written, are kept in the private archive of the program.

**A state without a free place.** If every block of the best state is frozen, the return to that state releases all blocks, so a free block is always left for a move. This draws no random number. With `--algo sa --kick 0` nothing is released: there every proposal on a frozen block is skipped and counted, so such a run still ends.

**The search itself refuses a level below the target.** A drop to a size below `--target` ends the run with an internal error. A run never gets there: a covering of the target size ends the worker first. The test also holds if a check of the file is wrong.

---

## 2. Options in a resume

Only what cannot change a move, an end or a record may differ. "Equal" means the effective value. The table has all 61 options of `search`.

| Option | Resume | Reason |
|---|---|---|
| `v`, `k`, `t` | Equal | Another problem |
| `target` | Equal | Decides when a descent ends |
| `lowest-target` | Equal | Limit that the user allowed. A resume must not move it |
| `start` | Equal | Used at every new start |
| `init` | Equal | Used at every new start |
| `child`, `parent` | Equal: number, order, size and SHA-256. The path may differ | One file is drawn by its place in the list |
| `planes` | Equal: size and SHA-256. The path may differ | Decides which points are locked |
| `algo` | Equal | Other moves |
| `threads` | Equal | Each worker has its own state and seed |
| `seed` | Equal | A record with another seed would be false |
| `stall`, `reinit`, `redrop`, `elite` | Equal | Decide restarts |
| `drift`, `kick`, `pool` | Equal | Other moves |
| `weights`, `local-min`, `wcap`, `w0` | Equal | Other weights |
| `keep-weights`, `mix`, `portfolio`, `forget` | Equal | Rule of the weights |
| `tenure`, `noise`, `aspire`, `tie-age` | Equal | Choice of a move |
| `t0`, `t1` | Equal | Temperature |
| `freeze`, `freeze-stalls` | Equal | Blocks that may not change |
| `drop-weighted`, `drop-hard` | Equal | Choice of the dropped block |
| `abandon`, `abandon-grow`, `abandon-floor` | Equal | End of an attempt |
| `level-wls2` | Equal | Other start of a level |
| `nw-until-unc`, `nw-until-stall` | Equal | End of the first phase |
| `gain-eval` | Equal | The moves are equal, but the counters of the two methods would be mixed |
| `race` | Equal | Decides which workers end early |
| `trace` | Equal | No effect on moves. Kept equal so that all trace files of a run have the same distance |
| `max-steps` | **May differ** | A limit of this session. If it is not above the stored step, no move is made; see 6.1 for a complete covering. A stop at a limit leaves no mark in the moves |
| `seconds` | **May differ** | Time limit of this session |
| `report`, `checkpoint` | **May differ** | Only when something is written |
| `priority` | **May differ** | Only speed |
| `audit` | **May differ** | Only checks, no random number |
| `dir` | **May differ** | A folder may be moved or copied |
| `resume` | **May differ** | The first session has 0, the next one 1 |
| `screen` | **May differ** | Only the output on the terminal ([TERMINAL_SCREEN.md](TERMINAL_SCREEN.md)). Not in the session text |
| `exact-r`, `exact-tries`, `exact-nodes`, `exact-max-unc`, `shrink-tries` | Not stored | Refused with any value |

Count: 47 equal, 9 may differ, 5 not stored. A self-test compares the table with `OPTION_TABLE` in `src/options.hpp`, so a new option without a rule is an error.

---

## 3. Identity of the engine

| Line | In a resume |
|---|---|
| `program`, `version` | Equal |
| `variant` (plain, optimized) | Equal. The fingerprints of the variants differ: the optimized variant records a bulk load of blocks as one mark (`OPT_BULK`); the moves are the same ([BUILD.md](BUILD.md)) |
| `source_tree_hash` | **Equal.** The version alone is not enough, because a development version keeps its version string while the engine changes |
| `compiler`, `compiler_options` | Equal. The same sources can round differently: annealing and forgetting use floating-point numbers |
| Commit and its state; SHA-256 of the program file | In the session part. May differ, except below |

- The hash covers `CMakeLists.txt`, `cmake/` and `src/`. A change that touches only tests or documents does not prevent a resume. A changed comment in `src/` does. This is strict on purpose: nobody has to judge whether a change matters.
- **How an old run is continued:** build the commit that the message names. The message gives the stored commit, its state, and both hashes. If the state was "modified", it says that the commit alone is not enough.

**If the hash is "unknown"** (compiled without CMake, for example the test programs):

| Stored | Now | Result |
|---|---|---|
| known | known | Compare |
| unknown on one or both sides | | Two unknown values are **not** equal. Accepted only if the SHA-256 of the program file is known on both sides and equal: then it is the same program. Otherwise refused |

A run with an unknown hash may start and save. The log shows "unknown".

### 3.1 The mathematical library

Annealing takes `log` and `pow` from the C library: `log` for the acceptance table with 4,096 entries, `pow` for the temperature. Local search uses neither. Another version of the library or another processor can change their last bit.

**Rule.** The checkpoint of an annealing run holds a fingerprint of the numbers themselves. Every resume computes it again and compares, also without an open group. Another value is refused under the name `numerics`. The version of the library is **not** compared: a new version that gives the same numbers changes no move. It stands in the session part as `math_library`, only as information. On Windows the runtime is linked into the program, so the field is `UCRT (static, in the program file)`, and an update of Windows does not change these numbers. On Linux it is `glibc <version>`: the release files use the glibc of the system, so an update of glibc can change these numbers, and then the fingerprint refuses the resume.

**`numerics`** is the SHA-256 of these `f32` numbers:

1. −ln((i + 1/2) / 4096) for i = 0 to 4,095, the acceptance table of the worker;
2. the temperature of a group that begins n × 1,024 steps after the cooling cycle, for n = 0 to `--stall` / 1,024, but at most 2^20 numbers. Without `--stall` there is one constant temperature: one number.

**It covers every temperature of a run.** A group of 1,024 proposals begins only when no group is open, and it ends early only with a covering. After a covering, a new start or a kick, the cooling cycle begins again at the present step. So every group begins a multiple of 1,024 steps after the cycle. From `--stall` steps on the search restarts, so no group begins later than `--stall`.

**Not covered:** group starts from 2^30 = 1,073,741,824 steps after the cycle on, which need a `--stall` above that number. The first 2^20 are compared, and an open group is still compared bit by bit.

It is computed once for each start of the program.

---

## 4. Open group of annealing

1. If no group is open, a new one begins: temperature from (`step` − `cycle`) / `stall`, one sample of the uncovered sets, `groupLeft` = 1,024.
2. The program makes min(`groupLeft`, limit − `step`) proposals at `groupTemperature` and subtracts them.
3. A covering ends its group at once: `groupLeft` = 0. This also holds if it comes with the last allowed proposal.
4. The test for a restart is made **only when `groupLeft` is 0**.
5. Signals, time and stops by other workers are read only between calls. So a group stays open only at a step limit.

**Why a resume then makes the same moves.** A proposal depends on the random state, the blocks, the uncovered sets and the temperature. The first three are stored. The temperature is computed only for a new group; for an open one it is taken from the file, bit by bit. The restart test, the only other place that uses `cycle` or draws numbers between groups, happens after the same proposals as without the break. The sample is taken only in step 1, so the counters are equal too.

**Checks when loading**

- Without `--algo sa`: both fields zero.
- `groupLeft` 0 to 1,023. If 0, the temperature is exactly 0.
- If above 0: the group began at `step` − (1,024 − `groupLeft`), and this is not before `cycle`. **The temperature is computed again** from `cycle`, `stall`, `t0`, `t1` and that step, and must be equal bit by bit. One function serves the search and the check. This is exact if `pow` gives the same numbers, which `numerics` tests first (3.1).

---

## 5. Counters of the whole run, and the best covering

- `uncSum`, `uncN`, `pairEvals`, `uncEvals` and `halvings` continue after a resume. The result event gives **both** values: the plain names give the value of the session, the names with `_run` give the whole run. After a resume, the values of the whole run equal those of a run without a break.
- **Samples:** one before each move; in annealing one for each group.
- **Time:** `usedSeconds` is the time of all sessions. `wall` is the time of the session.
- **Not stored:** peak memory (of the process); counters of the exact repair, which no search calls, so they are 0; sums for the present line of the trace. Each session starts a new trace file.
- **Best covering:** `eliteCover` with `solved` and `eliteHash`. When loading, it is counted again and its text is hashed, so a changed `solved` cannot claim a covering that does not exist.
- The smallest covering of the run is the smallest one of all workers. It is not a field, because each worker saves on its own.

---

## 6. State with a covering below `--lowest-target`

`--lowest-target` must be equal, so such a state comes from a run that had already stopped for this reason, or that ended at that moment.

1. After **all** workers are loaded and before any thread starts, the program looks at each worker: `eliteCover`, and `pts` without repeated blocks if nothing is uncovered. The second one matters, because a run can stop between a covering and its report.
2. If one has fewer blocks than the limit: **no worker makes a move.** `step`, `rng` and `th` stay as they are.
3. The covering is counted. If its file is missing in the folder, it is written again, by the rules of 6.2, and never over another file.
4. The log gets `start`, one event `below_lowest_target` for each such covering, and `result` with this stop reason. Exit code 4.
5. No checkpoint is written, because no state has changed. **One exception:** the state holds such a covering that is complete but not reported, because its file could not be written. Then the worker reports it as in the search, with `cover` and `below_lowest_target`, and then saves its state. It makes no move and draws no random number. If this resume is ended between the events and the state, or cannot save it, the next one writes both events again: section 4.4 of [RESUME_AND_STOP.md](RESUME_AND_STOP.md).

### 6.1 Complete covering and a limit that is reached

A stored state can have no uncovered sets: the run ended at its target, or a signal, another worker or the time limit stopped it between a covering and its report, or a checkpoint was saved at that moment. If the covering is not below `--lowest-target`, the resume treats it **as a run without a break does**: count, save and report the covering (only if it is not reported yet), then, if the target is not reached, go back and drop a block. This makes no move, but it uses random numbers. **Only then is the step limit tested.** So a resume with a limit that is not above the stored step gives the state in which a run without a break ends at that step.

### 6.2 Files of coverings

**A covering never replaces a file.** One function saves every covering, in the search and in this section:

1. The name is free: the complete temporary file gets this name by an operation that fails if the name exists.
2. The name holds the same content: the file is used as it is.
3. The name holds another content: the next name is tried, `..._w<worker>.txt`, then `..._w<worker>_2.txt` and so on. One event `save_problem` names both files. This is not an error.
4. The name cannot be used, or its content cannot be read, for 2 seconds: `.other`, `.other_2` to `.other_9`, by the same rules. At the end the run reports an error.

The names of the same worker are examined first, up to the first free one: if one of them already holds the covering, it is used, without an event. A resume writes the file of the smallest covering again if it is missing.

Messages and events name the file that holds the covering. `near_` files are different: they are intermediate states, and a later one with the same name replaces the earlier one.

**Temporary files** (`.tmp`, `.previous.tmp`): an old name is removed, then the file is created exclusively. So a second name of another file is removed, and its content is never written over. The program treats these temporary names in the run folder, such as `worker_<n>.ckpt.tmp` and `cover_*.txt.tmp`, as its own and disposable, and deletes them: use a separate, new folder for each search (`--dir`) and keep no other files in it.

### 6.3 Symbolic links

If the name of a checkpoint were a symbolic link to its own temporary name, the removal of the temporary name would remove the only copy of the content. So:

1. **A run folder with a symbolic link is refused,** also with a broken one, whatever its name is. This happens in step 3 of section 7, before anything is written. The message names the entry.
2. **The run folder itself may be reached through a link.**
3. **Only symbolic links are refused.** Files of cloud folders and junctions can also be reparse points of Windows. They are not refused.
4. **In addition, the functions that save never use a name that is a symbolic link.** They test the name, and for a checkpoint the name of the previous copy, before a temporary file is removed or written, change nothing and return a reason. The content then goes to `.other`, as in rule 4 of 6.2, and the run ends with an error.

**Limits.** Not covered: a link that another program creates in the folder during the run, after the listing, for example to a temporary name of the engine; and a link outside the folder that points into it. A resume gives its target other content, as every program does that replaces a file.

---

## 7. Order when loading

| # | Step | Writes |
|---:|---|---|
| 1 | Read the command, refuse options and combinations, read the input files | Nothing |
| 2 | With `--resume 1` the folder must exist | Nothing |
| 3 | List the folder. If it exists and cannot be listed completely, or if an entry is a symbolic link (6.3): **refuse**. Read the first 8 bytes of every `worker_*.ckpt`, `worker_*.ckpt.previous` and `worker_*.ckpt.other` to `.other_9`. On Windows, capital letters in the names make no difference. The old identifier `COVCKP06` under any of these names: **refuse**. Without `--resume`: if `log.jsonl` exists, **refuse** | **Nothing**, no lock, no log |
| 4 | Without `--resume`: create the folder | Folder |
| 5 | Lock the folder | `run.lock` |
| 6 | Without `--resume`: look for `log.jsonl` again. Without `--resume` and with `--trace`: make the trace files, or refuse. Open the log. From here on, an error is also an event | Trace files, `log.jsonl` |
| 7 | For every worker: a file with another name exists, the file is missing, the file cannot be read: refuse | – |
| 8 | For every worker: identifier, format number, length, **SHA-256** | – |
| 9 | Identity, then configuration, then `numerics` (3.1) | – |
| 10 | Checks of 1.4 that need no structure, for every worker | – |
| 11 | Build the structures, compare, audit | – |
| 12 | Decide by section 6 whether any worker may move. With `--resume 1` and `--trace`: make the trace files, or refuse | Trace files |
| 13 | Event `start` with the step of each worker. Then the coverings of section 6, or the threads | Log, perhaps a covering |

- **All** workers pass steps 7 to 10 before the first structure is built. So no run begins with only some of its states.
- **A file of format 1** is refused in step 8, after the lock and with an error event in the log. The checkpoint itself is not changed. The message says which earlier programs wrote this format, and that `log.jsonl` of the folder can name the program.
- Step 3 comes before the lock, so another run may be active. This does no harm: this program never writes `COVCKP06`. A file that is missing or in use in step 3 is not judged there, but in step 7.
- Step 3 is also made without `--resume`, so a new start does not write into a folder of an old run.
- The previous copy and files with another name have the same format and are never taken automatically.

**Message for a file with the old identifier `COVCKP06`:** its name, "old format COVCKP06, which this program does not read", and "continue it with the program that wrote it, with the same variant and options". It says that `log.jsonl` of the folder can name the program. The old file is not converted and not changed.
