# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Luiz Bizzio
# Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
"""The list of runs (runs.tsv) and its checks. Every program start of the driver stands in full in that list. Starts no program.

  python -I -B commands.py        checks the list against the references in this folder and prints the numbers

The list holds the commands of N3. for_stage() adds --lowest-target from commit 3c on, and check_row() examines it. From 4e on it
also adds one run, X3L: X3 with the limit 200,704, the end that X3 had until 4d.

Sets: U test programs, E the N3 configurations, G additional configurations, F commands that must be refused, M the two
changed copies. run_tests.py checks the whole list before the first start, and each command again directly before its start.
"""
import json
import sys
from collections import Counter, namedtuple
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import common as c
from common import Stop

Row = namedtuple("Row", "label set run session cell programs steps workers stored command")
EXPECTED = {"U": 10, "E": 56, "G": 44, "F": 16, "M": 2}                         # program starts, 128 together
COMPARISONS = {"A": 52, "B": 22, "C": 4}                                        # set E
SELFTEST = "<PROGRAM> selftest --seed 1"
PROFILE = "<PROGRAM> profile --pv 57 --k 13 --t 3 --parent <IN>/seed_57_13.txt --out <OUT>/profile.csv --top 3 --nodes 2000 --seed 1"
DIRECT = {"U1": "<PROGRAM> <IN> <OUT>", "U2": "<PROGRAM> <IN> <OUT>", "U3": "<PROGRAM> <IN> <OUT>", "U5": "<PROGRAM> <IN> <OUT>", "M1": "<PROGRAM> <IN> <OUT>",
          "U4_1": "<PROGRAM> <IN> <OUT> 1", "U4_6": "<PROGRAM> <IN> <OUT> 6"}
TWO_SESSIONS = {"C1", "C2", "G15"}

# Refused commands: the message that must appear. The steps are 1, in case a command is not refused.
SIZES, TARGET = "need t in {2,3}, t < k < v < 128, k <= 32", "need 1 <= target <= start"
REFUSED = {"F1": SIZES, "F2": SIZES, "F3": SIZES, "F4": SIZES, "F5": TARGET, "F6": TARGET, "F7": "unknown option --unknown", "F8": "a --parent file is not a covering"}

# Options that a command of set G may have in addition to the cell and the fixed values.
EXTRA = {"--init", "--parent", "--child", "--planes", "--stall", "--freeze", "--freeze-stalls", "--reinit", "--redrop", "--elite", "--tenure", "--aspire", "--keep-weights",
         "--drop-weighted", "--w0", "--wcap", "--trace", "--tie-age", "--portfolio", "--algo", "--audit", "--priority"}


STAGE = "1"                                            # set by the driver, as in compare.py
ADDED = " --lowest-target "                            # from commit 3c on, at the end of every search and profile command


def lowest_target(row):
    """The value of --lowest-target for a command: the lowest authorized target of its cell in the N3 table (common.CELLS).
    Refused commands of set F with another cell get their own target. None: a command without this option."""
    words = row.command.split(" ")
    if words[1:2] not in (["search"], ["profile"]): return None
    o = dict(zip(words[2::2], words[3::2]))
    size = (int(o["--pv"]) - 1 if "--pv" in o else int(o["--v"]), int(o["--k"]), int(o["--t"]))
    if size in c.BY_PARAMETERS: return c.BY_PARAMETERS[size].lowest
    if row.set != "F": refuse(row, 3, "unknown cell")
    return int(o["--target"])


def for_stage(rows, stage):
    """The commands for the engine of this stage. runs.tsv keeps the commands of N3, without the option."""
    if stage < "3c": return rows
    if stage >= "4e": rows = [x for r in rows for x in ([r, long_run(r)] if r.label == "X3" else [r])]
    return [r if lowest_target(r) is None else r._replace(command=f"{r.command}{ADDED}{lowest_target(r)}") for r in rows]


LONG_STEPS = "200704"


def long_run(row): return row._replace(label="X3L", run="X3L", steps=LONG_STEPS, command=row.command.replace(f" --max-steps {row.steps} ", f" --max-steps {LONG_STEPS} "))


def expected_starts(): return {**EXPECTED, "E": EXPECTED["E"] + (2 if STAGE >= "4e" else 0)}


def original(row):
    """The row without the added option. Refuses a missing option, another place or another value."""
    if STAGE < "3c" or row.command.split(" ")[1:2] not in (["search"], ["profile"]): return row
    command, found, value = row.command.rpartition(ADDED)
    base = row._replace(command=command)
    if not found or ADDED.strip() in command or value != str(lowest_target(base)): refuse(row, 3, "--lowest-target missing, twice, not at the end, or with another value than the cell table")
    return base


def load(path):
    lines = Path(path).read_text(encoding="ascii").splitlines()
    if lines[0].split("\t") != list(Row._fields): raise Stop("precondition", "runs.tsv has other columns")
    out = []
    for line in lines[1:]:
        r = Row(*line.split("\t"))
        out.append(r._replace(session=int(r.session), programs=r.programs.split(","), workers=int(r.workers)))
    return out


def arguments(template, program, folder, out):
    """The argument list of a command. Only the three placeholders are replaced."""
    result = []
    for word in template.split(" "):
        if word == "<PROGRAM>": word = str(program)
        elif word == "<IN>": word = str(folder)
        elif word.startswith("<IN>/"): word = str(folder / word[len("<IN>/"):])
        elif word == "<OUT>": word = str(out)
        elif word.startswith("<OUT>/"): word = str(out / word[len("<OUT>/"):])
        if "<" in word: raise Stop("precondition", f"placeholder not replaced: {word}")
        result.append(word)
    return result


def refuse(row, number, text): raise Stop("precondition", f"command {row.label} refused, check {number}: {text}")


def options(row, command):
    """Option names and values. Refuses a repeated option and anything that is not a pair."""
    words = command.split(" ")
    if words[:2] != ["<PROGRAM>", "search"]: refuse(row, 1, "not a search command")
    names, values = words[2::2], words[3::2]
    if len(names) != len(values) or not all(n.startswith("--") for n in names) or any(v.startswith("--") for v in values): refuse(row, 1, "not a list of options with one value each")
    if len(set(names)) != len(names): refuse(row, 2, "an option occurs twice")
    return dict(zip(names, values))


def blocks_in(path): return sum(1 for line in Path(path).read_text(encoding="ascii").splitlines() if line.strip())


def check_search(row, rows, data):
    """The rules of the N3 protocol, section 8. `data` holds the starting files."""
    o = options(row, row.command)
    if "--target" not in o: refuse(row, 2, "no --target")
    cell = c.BY_PARAMETERS.get(tuple(int(o.get(x, 0)) for x in ("--v", "--k", "--t")))
    if cell is None or cell != c.CELLS.get(row.cell): refuse(row, 3, "unknown cell, or another one than in the list")
    target = int(o["--target"])
    if target != cell.target or target < cell.lowest or target < cell.known: refuse(row, 3, "target below the authorized value, or another target")

    given = [name for name in ("--child", "--parent") if name in o]
    if "--start" in o:
        if given: refuse(row, 4, "both --start and a starting file")
        initial = int(o["--start"])
    elif len(given) == 1:
        if o[given[0]] != f"<IN>/{cell.file}": refuse(row, 4, "another starting file")
        blocks = blocks_in(data / cell.file)
        if blocks != cell.blocks_in_file: refuse(row, 4, f"{cell.file} has {blocks} blocks")
        initial = blocks - 1 if given[0] == "--parent" else max(blocks - 1, target)      # worker.hpp 438-441; for --parent an upper value
    else: refuse(row, 4, "the initial number of blocks is not known")
    if initial != cell.initial or initial < target: refuse(row, 4, f"initial number of blocks {initial}")

    if "--seconds" in o: refuse(row, 5, "--seconds")
    seconds = "0.01" if row.run == "G18" else "9999"
    fixed = {"--max-steps": row.steps, "--seed": "77", "--threads": str(row.workers), "--race": "1" if row.run == "G19" else "0", "--report": seconds, "--checkpoint": seconds, "--dir": "<OUT>"}
    for name, value in fixed.items():
        if o.get(name) != value: refuse(row, 5, f"{name} is {o.get(name)}, expected {value}")
    if not 1 <= row.workers <= 4: refuse(row, 5, "number of workers")
    if not 0 < int(row.steps) <= 200000 and not (STAGE >= "4e" and row.label == "X3L" and row.steps == LONG_STEPS): refuse(row, 5, "number of steps")

    if ("--resume" in o) != (row.session == 2): refuse(row, 6, "--resume at a wrong place, or missing")
    if row.session == 2:
        first = [r for r in rows if r.run == row.run and r.session == 1]
        if len(first) != 1 or row.run not in TWO_SESSIONS: refuse(row, 6, "no first session")
        rest = {k: v for k, v in o.items() if k not in ("--max-steps", "--resume")}
        if o["--resume"] != "1" or rest != {k: v for k, v in options(first[0], first[0].command).items() if k != "--max-steps"}: refuse(row, 6, "options differ from the first session")
        if int(row.steps) <= int(first[0].steps): refuse(row, 6, "not more steps than the first session")
    if row.set == "G":
        extra = set(o) - set(fixed) - {"--v", "--k", "--t", "--target", "--resume"} - EXTRA
        if extra: refuse(row, 1, f"options that are not in the plan: {sorted(extra)}")


def check_row(row, rows, data, reference):
    """Without the added option, every command must be the one of runs.tsv, and in set E the one of the N3 record."""
    row, rows = original(row), [original(r) for r in rows]
    if any(p not in c.PROGRAMS for p in row.programs): refuse(row, 1, "unknown program")
    if row.label in DIRECT:
        if row.command != DIRECT[row.label] or row.set not in "UM": refuse(row, 1, "not equal to the plan")
    elif row.label == "S1":
        if row.command != SELFTEST: refuse(row, 1, "not the self-test of N3")
    elif row.label == "G21":                                                    # tries 154 blocks for (56,13,3), known value 133
        if row.command != PROFILE or blocks_in(data / "seed_57_13.txt") - 1 < c.CELLS["56"].lowest: refuse(row, 1, "not equal to the plan")
    elif row.set == "F":
        o = options(row, row.command)
        if row.label not in REFUSED or o.get("--max-steps") != "1" or o.get("--dir") != "<OUT>" or "--resume" in o: refuse(row, 5, "not a command that must be refused, or without the limit of one step")
    else: check_search(row, rows, data)
    if row.label == "X3L":
        if row != long_run(next(r for r in rows if r.label == "X3")): refuse(row, 1, "not X3 with the limit 200,704")
    elif row.set == "E":                                                        # the same commands as in N3, taken from its records
        for program in row.programs:
            stored = json.loads((reference / f"{row.run}_{program}.json").read_text(encoding="ascii"))["commands"]
            if stored[row.session - 1] != row.command or len(stored) != (2 if row.run in TWO_SESSIONS else 1): refuse(row, 1, "not equal to the N3 record")
    if row.label == "M2" and row.command != next(r.command for r in rows if r.label == "R01"): refuse(row, 1, "not equal to R01")


def check_all(rows, data, reference):
    """The whole list. Returns the planned starts."""
    if len({r.label for r in rows}) != len(rows): raise Stop("precondition", "a label occurs twice")
    for row in rows: check_row(row, rows, data, reference)
    counted = Counter()
    for row in rows: counted[row.set] += len(row.programs)
    if dict(counted) != expected_starts(): raise Stop("precondition", f"program starts {dict(counted)}, expected {expected_starts()}")
    have = {f"{r.run}_{p}" for r in rows if r.set == "E" and r.label != "X3L" for p in r.programs}
    if have != {p.stem for p in reference.glob("*.json")}: raise Stop("precondition", "set E and the reference files do not name the same runs")
    if len(have) != COMPARISONS["A"] or sum(r.stored != "-" and r.session == 1 and r.label != "X3L" for r in rows) != COMPARISONS["B"]: raise Stop("precondition", "another number of comparisons")
    known = {f"{r.run}_{p}" for r in rows if r.set == "G" for p in r.programs}
    if known != {p.stem for p in (reference.parent / "step1").glob("*.json")}: raise Stop("precondition", "set G and the reference files of step 1 do not name the same runs")
    if {r.label for r in rows if r.set == "F"} != set(REFUSED): raise Stop("precondition", "the refused commands are not complete")
    return [{"label": r.label, "program": p, "command": r.command} for r in rows for p in r.programs]


if __name__ == "__main__":
    try:
        for STAGE in ("1", "3c", "8c"):                # the module variable: without and with --lowest-target, and with X3L
            planned = check_all(for_stage(load(c.HERE / "runs.tsv"), STAGE), c.HERE.parent / "data", c.HERE.parent / "reference" / "n3")
            print(f"stage {STAGE}: {len(planned)} program starts, all commands accepted. Nothing was started")
    except Stop as stop: sys.exit(f"STOP ({stop.kind}): {stop.message}")
