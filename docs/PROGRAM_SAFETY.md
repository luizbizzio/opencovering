# Threads, trace files, deletion of a point, exact fill

How the program shares data between its threads, what it does when a thread or a trace file cannot be made, and two rules that keep a start and the exact fill defined. Written with Anthropic Claude; reviewed by AI systems only, not by a person.

**No rule of this document changes a move.**

---

## 1. Variables shared by the workers

**Evidence: code reading.** No test can show a data race for certain. The table lists every variable that more than one thread uses, and how it is protected.

`bestBlocks` is atomic. It is written only by `Shared::reported()`, while the caller holds the lock `covering` or no worker runs yet. The main thread may read it at any time. The progress line reads it once, so both parts of the line use the same value.

| Variable | Written by | Read by | Protection |
|---|---|---|---|
| `Shared::bestBlocks` | Workers | Workers, main thread | Atomic. Written only with the lock `covering` |
| `Shared::keptBlocks` | Workers | Workers | Lock `covering` |
| `Shared::elsewhere` | Workers | Workers; main thread after the threads are joined | Lock `mu` |
| `Shared::log` (the file) | Workers | – | Lock `mu` for every line. The pointer is set before the threads and closed after them |
| `Shared::logFailed`, `below` | Workers | Main thread after the threads are joined | Atomic |
| `Shared::begin` | Main thread, before the threads | All | Not changed later |
| `gStop`, `gCause` | Workers, main thread, signal handler | All | Atomic |
| `live` in `searchWithLog()` | Main thread, workers | Main thread | Atomic |
| `errors`, `nameless` in `searchWithLog()`, one place for each worker | The thread of this worker. The main thread, if there is no such thread or after it is joined | Main thread after the threads are joined | Never two threads at the same time |
| `Config`, options, tables of constants | Main thread, before the threads | All | Not changed later |
| `known` in `checkpoint::numerics()` | The first caller | All | Its own lock |
| `hash` of the program file in `checkpoint.hpp` | The first caller | All | Made once. The language protects this |
| A `Worker` object with its states, parents and trace | Its own thread | Main thread before the thread begins and after it is joined | Never two threads at the same time |
| The numbers of the live screen | Each worker its own block | Main thread | Relaxed atomic stores and loads ([TERMINAL_SCREEN.md](TERMINAL_SCREEN.md), section 4) |
| Files of the run | Workers | Workers | States, traces and `near_` files have the number of the worker in their name. Coverings: lock `covering` |
| Counters of a profile build | Each thread its own | – | `thread_local`. Not in the normal programs |

**Order of the locks:** `covering` before `mu`, never the other way round. No file is written while `mu` is held, except the line of the log.

## 2. Threads

1. Every thread is joined on every way out of the search, also after an exception.
2. If a thread cannot be made: no further thread is tried. The workers that run stop at the next look at `gStop`, save their states and write their event `stop`, with the reason `error` unless they had already ended.
3. The log gets one event `error` with `stage` `search`, the worker without a thread, its step, and the message of the system. There is no event `result`. The run ends with exit code 1.
4. A worker without a thread writes nothing: no state, no covering, no `near_` file. If it has a trace file (section 3), the file stays with its first line.

**What a later resume does**

| Case | Files after the failure | Later resume |
|---|---|---|
| New start, first thread | Log, no state | Refused: the state of worker 0 is missing. A new start is refused too, because of the log. **Use another folder** |
| New start, a middle or the last thread | Log, states of the workers before it | Refused: the state of the first worker without a thread is missing. A new start is refused. Nothing is changed. **Use another folder.** The coverings and the states stay readable |
| Resume, any thread | Workers before it: new states. The others: their states as they were, byte for byte | Goes on with every worker from its own state. The end is that of a run without a break |

A new start without all states cannot be continued: a missing state is never replaced by a new start of one worker.

### 2.1 Errors

1. Every worker has a place for its errors. A second error of the same worker is added to the first one.
2. After all threads are joined, one error output names every worker with its errors, and every file that is not under its name.
3. **On every way out** the program looks whether each line of the log was written and whether the log could be closed. If not, the error output says so, also after another error.
4. No exception leaves a thread. This holds for the search, for the last closing of the trace file and for the writing of an error.
5. If there is no memory for the text of an error, the worker is named without its text, and the log counts as not complete.

**Limit:** a real lack of memory. The rules hold for requests that fail inside a worker. If the main thread cannot get memory for the last message either, the program can end without it.

## 3. Trace files

If the trace of a worker cannot be made, the run is refused before the search. The names of the files and the other rules are in section 1 of [RESUME_AND_STOP.md](RESUME_AND_STOP.md).

1. With `--trace`, the files of all workers that will search are made before any worker makes a move. The first line, with the names of the columns, is written and handed to the system.
2. **New start:** all workers. The files are made after the folder is locked and **before the log is opened**. **Resume:** the workers that can make a move, after all states are examined and before the event `start`. A worker at its limit of steps or at its target gets no file.
3. If one file cannot be made: a message with the worker, the file and the cause, exit code 1, no move.
   - The files that this start has made are removed, see below.
   - New start: there is no `log.jsonl`, so the folder can be used again.
   - Resume: states and coverings are not touched. The log gets one event `error` with `stage` `start` and the worker. There is no event `start`.
4. The event `trace_file` comes directly after `start`. `step` is the step at which the session begins.
5. A write error during the search: the search goes on without this trace, the log says so, exit code 1 at the end.

**What is removed.** Only a trace file that this process has just made with "only if it does not exist", and that nobody else has changed. The program remembers the open file, not only its name. Before the removal it opens the name again and compares the number that the system gives to a file, the length, and every byte with the first line that it wrote. On Windows the file is removed through the same handle that was compared, and nobody else can have it open. So neither another file nor a change can come between. If anything is unexpected, the file stays and the message names it, on every way out of a start that fails.

On Linux a moment remains between the comparison and the removal, and another program can have the file open. No test provokes this.

**What can stay after a refusal:** the folder itself, if it did not exist, and the empty `run.lock`. Neither prevents a new start.

**An end by force** between the first file and the log leaves trace files with one line and no log. The folder can be used: the next start uses the next free names.

## 4. Deletion of a point

`--init pad`, `greedy` and `exact` delete a drawn point `x` of a covering with one more point and drop one block that does not contain `x`.

**Rule.** `pointToDelete()` draws `x` with `rng.below(v + 1)`. If some block does not contain `x`, `x` is used, without another draw. Otherwise it draws once more, among the points that are missing in at least one block.

**The function always ends.** It has no loop that waits for a lucky draw. It makes at most two draws and looks at each block at most `v + 2` times. If every point lay in every block, the list of the second draw would be empty, and the function throws an error instead of drawing. This cannot happen in the program: a block has `k` points, the parent has `v + 1`, and `k < v` is demanded, so each block misses at least two points, and each parent has a block.

**After the choice** the list of blocks without `x` is never empty, so the drop is always defined.

The command `profile` goes through all pairs of a point and a block that avoids it, so it never meets this case.

## 5. Exact fill

The search for the best labels gives up a hole in a loop, not by calling itself. With `k = 32`, `t = 3` one block has 4,960 triples, and a call for each hole could need more stack than a thread has.

**Depth.** A call is made only for a core that gets a label, and such a core is not used again below this call. So there are at most as many nested calls as cores, plus one. The depth does not depend on the holes.
