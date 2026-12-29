# Resume and stop

What the program does at a stop, at a resume and when a file cannot be written. The checkpoint itself is described in [CHECKPOINT_FORMAT.md](CHECKPOINT_FORMAT.md). Written with Anthropic Claude; reviewed by AI systems only, not by a person.

**No rule of this document changes a move.** Moves are the choices of the search. Its random numbers and its states stay the same too.

---

## 1. Trace files

1. The first session writes `trace_<worker>.csv`. A resume writes `trace_<worker>_s<session>.csv`. `<session>` is the number in the checkpoint plus one.
2. A trace file is always **made as a new file**. If the name is taken, by a file, a folder or a link, the next name is tried: `..._2.csv`, `..._3.csv` and so on. This happens after a session that was ended by force before it saved: the next session has the same number.
3. The files are made before the search, with their first line, the names of the columns. A new start makes one for every worker. A resume makes one for every worker that can still make a move. So a worker that ends early has a file without data.
4. For each file the log gets one event `trace_file` with `worker`, `step`, `session` and `file`. All of them follow the event `start`, and `step` is the step at which the session begins. An end by force between the file and the event leaves a file that is not named.
5. Before every saved state the lines are handed to the system. So after an end by force, the file holds all lines up to the saved step. It can hold later ones, which the next session writes again into its own file. A loss of power can lose lines.
6. **If a trace file cannot be made, the run is refused before any move,** exit code 1. The files made by this start are removed, unless another program has changed them. A new start leaves no log, so the folder can be used again. A resume leaves states and coverings as they are, and the log gets an event `error`. Details: section 3 of [PROGRAM_SAFETY.md](PROGRAM_SAFETY.md).
7. **If a line cannot be written during the search:** the search goes on without this trace, one event `save_problem` names the file, and the run ends with an error and exit code 1. The states and coverings are saved.

**The first line after a resume.** The number of moves and the means (columns `moves` to `share_nonpositive`) and `halvings` count from the line before. A resume does not know the part before it, unless the session ended exactly at a line. The first six columns are always those of a run without a break.

## 2. Covering at a stop

The loop of a worker looks at the state at the top, in this order: stop, covering, limit of steps, time, save. After each reported covering it also looks at the clock: the time limit, the numbers of the screen, a progress line and a checkpoint when it is due. A covering is complete after a move, or after a new start or the drop of a block. It is reported at the next look, unless a stop comes between.

| Reason of the stop | Can a complete covering be left? | Why |
|---|---|---|
| Signal (Ctrl+C) | **Yes** | The stop is tested before the covering |
| Another worker reached the target | **Yes** | The same |
| Error of another worker, or of the log | **Yes** | The same |
| Another worker found a covering below the limit | **Yes** | The same |
| Limit of steps | No | Tested in the same pass, after the covering is reported |
| Time | **Yes** | The clock is also read after each reported covering, because the drop of a block can give a covering again without a move. A stop there leaves that next covering unreported |
| Own target | No | The covering is the reported one |
| Own error: the file of a covering cannot be written | **Yes** | Section 2.1 |
| Any other own error | Not treated | The worker ends without saving, because its state can be wrong. Its last saved state stays |

**Rule.** If the loop ends with a complete covering that is not reported:

1. It is checked directly. If the check fails, the worker ends with an error, as in the loop.
2. The state is saved, unchanged.
3. If the covering has fewer blocks than every **reported** one, it gets a file, by the rules of section 6.2 of [CHECKPOINT_FORMAT.md](CHECKPOINT_FORMAT.md). Several workers that stop at the same moment do not count each other, so each of them gets a file. The second name is `..._w<worker>.txt`.
4. The log gets the event `cover_at_stop`, with the fields of `cover`, the number of different blocks, and the file. `file` is null if rule 3 gives none.
5. `cover`, `smallest_cover` and the exit code do not count this covering. A resume that is not broken reports it with `cover`, once, and uses the same file. A broken one: section 4.4.

The state is saved before the file. If the file fails, or the process ends between the two, the saved state still holds the covering. A resume needs the states of all workers: section 2.1, rule 3. If the state could not be saved **and** the file fails: section 2.1, rule 5.

**No random number.** Rules 1 to 4 read the state and write files. The drop of a block, which draws numbers, follows only a report above the target.

**Below `--lowest-target`.** Then the covering is treated as in the loop, in this order: direct check, file, reading it back, change of the state, `cover`, `below_lowest_target`, everything stops, exit code 4, and at the end the state is saved. The event `cover` is written at the stop, because no search follows a covering below the limit. The state changes as in the loop, and no random number is drawn.

**File of a covering.** Before a new name is chosen, the names that this worker could use are examined: the one without a number of a worker, and its own ones. If one of them holds the covering, it is used. A covering below the limit in the search gets a file of its own for each worker.

### 2.1 Covering whose file cannot be written

**Rules**

1. A covering is handled in this order: direct check; **file**; for a covering below `--lowest-target` also reading it back; then the state (smallest size, size tried, last covering, smallest covering); then the event `cover`; then the target or the drop of a block. Before the file is there, nothing of the state changes and no event says that there is a covering.
2. If the file cannot be written under any name, the state is still "complete and not reported". The worker saves it as it is and ends with an error.
3. The program reads the saved state back, examines it as a resume does, and compares the covering in it with the covering that must be saved. If they differ, the state counts as not saved. If all is right, the error makes **two separate statements**:
   - The covering is preserved in this file. This is true whatever happens to the other workers. The file must be kept, even if the run cannot be resumed.
   - A normal resume writes the file and reports the covering **only if the checkpoints of all workers are in the folder and valid.** Then it does so by the rule of section 4, and the run goes on as if nothing had happened.
4. If the state got another name (`.other`), the same two statements hold for this file, and the error says that it must first get its right name: section 7 of [CHECKPOINT_FORMAT.md](CHECKPOINT_FORMAT.md).
5. **If the state cannot be saved either,** the error says that the covering is in no file and holds all its blocks, one after the other, with points from 1 on and semicolons between the blocks. It goes to the log and to the error output. This is a last resort.
6. **After all threads have ended:** if a covering has no file, the program looks whether every worker has a checkpoint under its right name and none under another name. If not, the last error says that the run cannot be resumed as it is, and names these workers. A worker whose new state could not be saved but whose older checkpoint is still there is not named, because a resume can begin there.
7. The exit code is 1 in all these cases.

**No command takes a covering out of a single checkpoint.** If the run cannot be resumed, the covering stays preserved in the file, but the program has no command to write it. `tests/regression/checkpoint.py` reads the format.

**All ways to a covering**

| Way | If its file cannot be written |
|---|---|
| In the search, also the last one, which reaches the target | Rules 2 to 5 |
| Below `--lowest-target`, in the search or at a stop | Rules 2 to 5. The resume writes `cover` and `below_lowest_target` and then saves the state, without a move. If it is broken between the two: section 4.4. See also section 6 of [CHECKPOINT_FORMAT.md](CHECKPOINT_FORMAT.md) |
| At a stop | The state was saved before. The error names it, or rule 5 |
| At a resume, a missing file of a reported covering | No move is made and no state is written. The error names the checkpoint, which holds the covering, with the two statements of rule 3 |
| Another worker has a file with a covering of this size or a smaller one | No file is needed |

**An end by force** can come at any moment. Between the file and the event: the file is complete, no event names it, and the last saved state is older. The resume finds the covering again, uses the same file and writes the event. After the event and before the next saved state: the next resume writes the event again, section 4.4. Before the file is complete: the covering is lost if no state holds it, and the resume finds it again from the last saved state.

**Not covered:** `profile`. It has no states. The same command finds the same coverings again.

## 3. Folder of an earlier run

**A new start in a folder with `log.jsonl` is refused,** whatever the content of the log is. The message names the file and says: another folder, or `--resume 1`. This happens after the search for links and old files, before the lock and the log. It is tested again after the lock is taken, because another run can begin and end between the two. Coverings without a log are allowed: section 6.2 of [CHECKPOINT_FORMAT.md](CHECKPOINT_FORMAT.md). A resume is not affected.

**After a forced end before the first save** the folder has a log and no state. Neither a new start nor a resume is possible there. Use another folder.

## 4. No event twice after a normal stop

### 4.1 Rule

At a resume, a complete covering in the state is reported only if it is **not** reported yet. A finished worker ends again at its target, without the event `cover`.

### 4.2 Why no field is needed for this

Let `P` be the blocks of the state, each one once and in rising order. **A complete covering in a saved state is reported if and only if `P` is equal to `lineage`.**

1. "Reported" means: the covering has its file. Then `P` is written into `lineage`, and directly after that the event. Nothing is saved between these two.
2. A state is saved at five places. (a) Inside the loop, after the look at the covering in the same pass: the state has uncovered sets, so it does not matter here. (b) After the loop. (c) After a covering failed to get a file (section 2.1). (d) At a resume, after a covering below the limit was reported (section 2.1): case 3, with the worker finished. (e) At the look at the clock after a reported covering: the state is the one that the next look at the top of the loop sees, as for a stop at (b).
3. **Reported ⇒ equal.** If the worker goes on after the report, it drops blocks at once, and case 4 applies. If it ends, the loop ends and nothing changes blocks or `lineage` before the state is saved.
4. **Not reported ⇒ not equal.** At (c) nothing has changed: the file comes before every change. So the state is the one that the look at the top of the loop has seen, as for a stop at (b) or a save at (e). While a worker searches, the state has exactly `aim` places for blocks: a new start, a drop and a return to the best state end with `aim` blocks, and a move changes a point, not the number. `lineage` is empty (after a new start), or it has `aim + 1` different blocks: a report sets `aim` to one less, and a restart sets both together. So `P` has at least 1 and at most `aim` blocks, and `lineage` has 0 or `aim + 1`.
5. **Equal blocks** only make `P` smaller. In case 3 both sides are made from the same `P`. In case 4 `P` stays below `aim + 1`.
6. **No random number** is drawn before the drop of a block, which is the last step of a report. So the random numbers of a state saved at (c) are those of a run without a break.

The checks of loading demand `lineage` with `aim + 1` blocks and, for a state with uncovered sets, `aim` places.

**What the state cannot show:** that the event reached the disk. If the log cannot be written, the run ends with an error that says so.

### 4.3 Missing file

At a resume the smallest covering of the run must have a file. If no worker with a covering of this size has one, it is written again, the event `cover_file_restored` names it, and no file is replaced. Limits:

- Only the smallest covering. The state does not hold larger ones.
- In the search only the first worker with a size gets a file, and the state does not say who was first. If several workers have a covering of this size, the file can hold the one of another worker.
- After an end by force the saved states can be older than the coverings. Then a file can be written that was not needed.
- The names are examined one after the other: without a number of a worker, then `_w<worker>`, `_w<worker>_2` and so on. **The search ends at the first free name with a number of a worker.** If somebody removed a file from the middle of this row, a later one is not found, and the same covering can get a second file. Nothing is lost and no `cover` event is repeated.

Coverings below `--lowest-target`: section 6 of [CHECKPOINT_FORMAT.md](CHECKPOINT_FORMAT.md).

### 4.4 Expected list of events

After a normal stop and a resume, the `cover` events of each worker are those of the run without a break, with equal fields (without the time) and in the same order. The order **between** workers depends on the system.

**Limit: events can appear again.** An event is written before the state that knows it. So the search goes back to the last **saved** state, and the events after this state appear again, if

- the process is ended by force, or
- the state cannot be saved, also at the end of a session, or
- a worker ends with an error other than that of section 2.1.

They are the same events, with equal fields except the times. A reader of the log can remove equal ones.

**The resume of a covering below `--lowest-target`.** This session makes no move. It writes the file, then `cover` and `below_lowest_target`, then saves the state. Exactly:

| The resume | `cover` and `below_lowest_target` in the log |
|---|---|
| Is not broken and saves its state | Once |
| Is ended by force after the file and before the events | The next resume writes them: once |
| Is ended by force after the events and before the state | The next resume writes them again: twice |
| Cannot save its state. It ends with an error, exit code 1 | The next resume writes them again: twice |

In every case the covering file is used again, so there is one file. No move is made, no random number is drawn, and the state at the end is that of a run without a break. Only the number of sessions and the time differ. The program has no event journal that makes each event exactly once.

`cover_at_stop` can appear more than once for a covering: at each stop that comes before its report.

## 5. Marks of `--tie-age 1`

1. Every block has a mark, 0 at the beginning. Among moves with the same gain, the program takes the one whose block has the smallest mark. If the marks are equal too, it draws one.
2. **A move** that exchanges one point of a block gives this block the present step as its mark. This also holds if all candidates are closed and one is drawn.
3. **Exception: the overwrite.** If no block that may be changed holds all points but one of the chosen uncovered set, the program draws a block and puts the missing points of the set into it. This counts as a step, but **the block keeps its old mark**. So such a block can count as older than it is.
4. A new start, the return to the last covering and the return to the best state set all marks to 0. The random exchanges directly after a return (`--drift`, `--kick`) set no marks.
5. If a block is dropped, the others keep their marks. So does the drop with `--level-wls2 1`, which has no return.

So "the block changed longest ago" is right only without an overwrite since the last return or new start.
