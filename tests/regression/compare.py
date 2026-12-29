# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Luiz Bizzio
# Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
"""What is compared between two runs, and how. Functions only: reads files and writes nothing.

snapshot() turns a run folder into the compared fields. The files in tests/reference/n3/ hold the same fields of the N3 runs.
A comparison returns a list of differences (place, first value, second value). An empty list means equal.
Every field of a log or checkpoint is either compared or named as not compared. An unknown field stops the work.
"""
import copy
import json
import re
import struct
import sys
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import checkpoint
import common as c
from common import Stop

# ---- log -------------------------------------------------------------------------------------

WORKER_EQUAL = {"worker", "size", "uncovered", "best", "overall_best", "steps", "accepted", "restarts", "smallest_cover",
                "exact_tries", "exact_hits", "exact_filtered", "exact_aborted", "abandons", "rescales"}
RESULT_EQUAL = {"smallest_cover", "target", "steps", "accepted", "open_size", "size_per_worker", "best_uncovered_per_worker", "mean_uncovered",
                "abandons_per_worker", "rescales_per_worker", "traj_hash_per_worker", "phase_switch_step_per_worker", "pair_evals_per_worker"}
NOT_COMPARED = {"start": {"utc", "command", "build", "hardware_threads", "resumed"}, "cover": {"utc", "wall"}, "stop": {"utc", "wall"},
                "progress": {"utc", "wall"} | WORKER_EQUAL, "result": {"utc", "wall", "peak_mib", "solved_at"}}
OPTIONS = {"v", "k", "t", "target", "dir", "start", "init", "child", "parent", "algo", "threads", "seed", "seconds", "max_steps", "stall", "reinit", "redrop", "drift", "kick",
           "pool", "weights", "local_min", "wcap", "tenure", "noise", "t0", "t1", "resume", "checkpoint", "report", "race", "exact_r", "exact_tries", "exact_nodes",
           "exact_max_unc", "shrink_tries", "priority", "audit", "aspire", "elite", "mix", "freeze", "freeze_stalls", "keep_weights", "drop_weighted", "tie_age", "drop_hard",
           "w0", "planes", "trace", "portfolio", "forget", "abandon", "abandon_grow", "abandon_floor", "level_wls2", "gain_eval", "nw_until_unc", "nw_until_stall"}
EQUAL = {"start": set(), "cover": WORKER_EQUAL, "stop": WORKER_EQUAL, "progress": set(), "result": RESULT_EQUAL}


STAGE = "1"                                            # set by the driver: the last commit of the plan that the tested engine contains


def allowed(kind):
    """Rows of step2_allowed.tsv to step7_allowed.tsv of this kind that apply to STAGE."""
    rows = []
    for name in ("step2_allowed.tsv", "step3_allowed.tsv", "step4_allowed.tsv", "step5_allowed.tsv", "step6_allowed.tsv", "step7_allowed.tsv", "screen_allowed.tsv"):
        lines = (Path(__file__).resolve().parent / name).read_text(encoding="ascii").splitlines()
        rows += [dict(zip(lines[0].split("\t"), line.split("\t"))) for line in lines[1:]]
    return [r for r in rows if r["kind"] == kind and c.STAGES.index(r["commit"]) <= c.STAGES.index(STAGE)]


def new_fields(event): return {r["field"] for r in allowed("new field") if r["place"] == event}


def new_events(): return {r["place"] for r in allowed("new event") if r["runs"] != "none"}


def read_log(folder, new=False):
    """Events in the order of the file. Decimal numbers stay texts, so that they are compared digit by digit.
    Events of a new kind that may occur are examined and left out. new: only these events."""
    events, everything = [], []
    for n, line in enumerate((Path(folder) / "log.jsonl").read_bytes().decode("utf-8", "replace").splitlines(), 1):
        try: e = json.loads(line, parse_float=str)
        except ValueError: raise Stop("error", f"log line {n} is not JSON", str(folder))
        kind = e.get("event")
        everything.append(e)
        if kind == "error": raise Stop("error", f"error event in the log: {e.get('message')}", str(folder))
        if kind == "below_lowest_target": raise Stop("improvement", f"event below_lowest_target in the log: {e.get('blocks')} blocks, file {e.get('file')}", str(folder))
        if kind == "save_problem": raise Stop("error", f"event save_problem in the log: {e.get('file')}, saved as {e.get('saved_as')}, {e.get('message')}", str(folder))
        if kind in new_events():
            if set(e) - {"event"} != new_fields(kind): raise Stop("error", f"event {kind}: fields {sorted(e)}", str(folder))
            if new: events.append(e)
            continue
        if kind not in EQUAL: raise Stop("error", f"unknown event {kind!r} in the log", str(folder))
        wrong = (set(e) - {"event"}) ^ (EQUAL[kind] | NOT_COMPARED[kind] | new_fields(kind))      # new fields: all of them, and no other
        if wrong: raise Stop("error", f"event {kind}: unknown or missing fields {sorted(wrong)}", str(folder))
        if not new: events.append(e)
    if STAGE >= "6c": check_trace_events(folder, everything)
    return events


def check_trace_events(folder, events):
    """Events `trace_file` may be left out of the comparison only if they are right (N4-06-03): in each session one group directly after `start`, in the
    order of the workers, each with a worker of the run, the step at which it begins, and a file name of this worker and this session. In a first session
    one for each worker. In a resume, a worker that cannot make a move has none. Numbers must be whole numbers in the log: Python takes true for 1 and
    false for 0 (N4-06-04)."""
    def wrong(text): raise Stop("difference", f"event trace_file: {text}", str(folder))
    sessions = []
    for e in events:
        if e["event"] == "start": sessions.append([])
        elif not sessions:
            if e["event"] == "trace_file": wrong("before the first `start`")
            continue
        sessions[-1].append(e)
    for start, *rest in sessions:
        found = [e for e in rest if e["event"] == "trace_file"]
        for e in found:
            for field, lowest in (("worker", 0), ("step", 0), ("session", 1)):
                if type(e[field]) is not int or e[field] < lowest: wrong(f"{field} is {e[field]!r}, not a whole number from {lowest} on")
            if not isinstance(e["file"], str): wrong(f"file is {e['file']!r}, not a text")
        if rest[:len(found)] != found: wrong("not directly after `start`")
        workers = [e["worker"] for e in found]
        every = list(range(int(start["options"]["threads"]))) if int(start["options"]["trace"] or 0) else []      # null: no --trace
        if start["resumed"]:
            if any(n not in every for n in workers) or workers != sorted(set(workers)): wrong(f"workers {workers} of {every}")
        elif workers != every: wrong(f"workers {workers} instead of {every}")
        for e in found:
            n, session = e["worker"], e["session"]
            if session != found[0]["session"] or (session != 1 if not start["resumed"] else session < 2): wrong(f"worker {n}, session {session}")
            if e["step"] != start["step_per_worker"][n]: wrong(f"worker {n}, step {e['step']} instead of {start['step_per_worker'][n]}")
            if not re.fullmatch(rf"trace_{n}{'' if session == 1 else f'_s{session}'}(_\d+)?\.csv", e["file"]): wrong(f"worker {n}, session {session}, file {e['file']}")


def observed(events):
    """Cover and stop events of each worker in its own order, and the result events."""
    workers, results = {}, []
    for e in events:
        fields = {k: v for k, v in e.items() if k in EQUAL[e["event"]]}
        if e["event"] in ("cover", "stop"): workers.setdefault(str(e["worker"]), []).append({"event": e["event"], **fields})
        elif e["event"] == "result": results.append(fields)
    return {"sessions": sum(e["event"] == "start" for e in events), "workers": workers, "results": results}


def differences(a, b, place=""):
    if type(a) is not type(b): return [(place, a, b)]
    if isinstance(a, dict):
        out = []
        for key in sorted(set(a) | set(b)):
            if key not in a or key not in b: out.append((f"{place}/{key}", "missing" if key not in a else "present", "missing" if key not in b else "present"))
            else: out += differences(a[key], b[key], f"{place}/{key}")
        return out
    if isinstance(a, list):
        out = [(f"{place}/length", len(a), len(b))] if len(a) != len(b) else []
        for n, (x, y) in enumerate(zip(a, b)): out += differences(x, y, f"{place}/{n}")
        return out
    return [] if a == b else [(place, a, b)]


# ---- checkpoint ------------------------------------------------------------------------------

MAGIC = 0x3630504B43564F43
FIELDS = [("magic", "Q"), ("v", "i"), ("k", "i"), ("t", "i"), ("seed", "Q"), ("cap", "i"), ("b", "i"), ("rng", "4Q"), ("step", "Q"), ("accepted", "Q"), ("lastImprove", "Q"),
          ("restarts", "Q"), ("cycle", "Q"), ("usedSeconds", "d"), ("solved", "i"), ("best", "i"), ("aim", "i"), ("overallSize", "i"), ("overall", "i"),
          ("lineage", "*B"), ("eliteCover", "*B"), ("frozenMasks", "*2Q"), ("frozenStalls", "i"), ("bestPts", "*B"), ("tabu", "*Q"), ("pts", "*B"), ("unc", "*I"), ("weights", "*i"),
          ("useWeights", "B"), ("localMin", "B"), ("wcap", "i"), ("forgetEps", "d"), ("delta", "d"), ("rescales", "Q"), ("abandons", "Q"), ("attemptStart", "Q"), ("uRef", "q"),
          ("nwPhase", "B"), ("phaseSwitchStep", "Q"), ("stamp", "*Q"), ("th", "Q")]      # order of Worker::save(); * = 64-bit length, then the entries
ELAPSED = "usedSeconds"                                # the only field that is not compared


def layout(data):
    """Name -> (position, length in bytes). Every byte of the file must belong to a field. Reads both formats."""
    if STAGE >= "4c":
        try: return checkpoint.layout(data)
        except checkpoint.Refused as e: raise Stop("error", f"not a complete checkpoint: {e}")
    return old_layout(data)


def old_layout(data):
    """layout() for the format COVCKP06, at any stage."""
    at, out = 0, {}
    try:
        for name, form in FIELDS:
            size = struct.calcsize("<" + form.lstrip("*"))
            if form[0] == "*":
                size *= struct.unpack_from("<Q", data, at)[0]
                at += 8
            out[name] = (at, size)
            at += size
    except struct.error: raise Stop("error", "checkpoint is too short")
    if at != len(data) or struct.unpack_from("<Q", data, 0)[0] != MAGIC: raise Stop("error", "not a complete stage 6 checkpoint")
    return out


def right_format(raw):
    """Format 1 from 4c on, format 2 from 4f on."""
    if ("frozen" in raw) != (STAGE >= "4f"): raise Stop("error", "a checkpoint of another format number")
    return raw


def content(raw): return {"bytes": len(raw), "sha256": c.sha256(raw)}


def checkpoint_fields(data, sealed=True):
    """Length and SHA-256 of each compared field. From 4c on these are the common fields of both formats: all of COVCKP06 without its
    identifier. The checksum of the file must be right, except for changes that this program makes in memory."""
    if STAGE < "4c": return {name: content(data[at:at + size]) for name, (at, size) in layout(data).items() if name != ELAPSED}
    try: raw = checkpoint.container(data) if sealed else checkpoint.parts(data)
    except checkpoint.Refused as e: raise Stop("error", f"checkpoint: {e}")
    raw = {**right_format(raw), **checkpoint.old_fields(raw)}
    return {name: content(raw[name]) for name, _ in FIELDS if name not in ("magic", ELAPSED)}


def common(stored):
    """A stored record as it is compared with this stage. From 4c on the identifier of the format is left out: it is the only field of
    COVCKP06 that format 1 does not have in another place."""
    return without(stored, {"magic"}) if STAGE >= "4c" else stored


def new_checkpoint_fields(data):
    """The fields that only format 1 has, without the number of sessions."""
    raw = checkpoint.container(data)
    return {name: content(raw[name]) for name in checkpoint.NEW if name != "sessions" and name in raw}


def run_values(folder):
    """Values of the whole run (4c), which a resume must continue: fields with the end _run of the last result, and the new fields of the checkpoints."""
    result = [e for e in read_log(folder) if e["event"] == "result"][-1]
    return {"result": {k: v for k, v in result.items() if k.endswith("_run")}, "checkpoints": {p.name: new_checkpoint_fields(p.read_bytes()) for p in sorted(Path(folder).glob("worker_*.ckpt"))}}


def checkpoints(folder, workers):
    found, names = sorted(p.name for p in Path(folder).glob("*.ckpt")), sorted(f"worker_{n}.ckpt" for n in range(workers))
    if found != names: raise Stop("error", f"checkpoint files {found}, expected {names}", str(folder))
    return {name: checkpoint_fields((Path(folder) / name).read_bytes()) for name in names}


# ---- a run folder ----------------------------------------------------------------------------

KNOWN_FILE = re.compile(r"log\.jsonl|worker_\d+\.ckpt|near_\d+_\d+_\d+_\d+_w\d+_u\d+\.txt|cover_\d+_\d+_\d+_\d+\.txt|trace_\d+\.csv")


def file_hashes(folder, prefix): return {p.name: c.sha256_file(p) for p in sorted(Path(folder).iterdir()) if p.name.startswith(prefix)}


NEW_FILES = {"worker_<n>.ckpt.previous": re.compile(r"worker_\d+\.ckpt\.previous"), "run.lock": re.compile(r"run\.lock")}      # step4_allowed.tsv, rows that may occur


def is_new_file(name): return any(r["runs"] != "none" and NEW_FILES[r["field"]].fullmatch(name) for r in allowed("new file"))


def previous_copies(folder, one_run=True):
    """Name of the checkpoint -> content of its previous copy. Each copy must be a complete checkpoint of the same cell and seed, and from
    4c on of the same configuration and program. one_run: False for the self-test, which uses its folders for several configurations."""
    out = {}
    for path in sorted(Path(folder).glob("*.previous")):
        name, data = path.name.removesuffix(".previous"), path.read_bytes()
        now, before = (Path(folder) / name).read_bytes(), layout(data)
        if STAGE >= "4c":
            a, b = checkpoint.container(data), checkpoint.container(now)
            same = checkpoint.old_fields(a) == checkpoint.old_fields(b) and all(a[x] == b[x] for x in ("identity", "worker", *(["configuration"] if one_run else [])))
        else:
            size = sum(before[x][1] for x in ("magic", "v", "k", "t", "seed"))
            same = data[:size] == now[:size]
        if not same: raise Stop("difference", f"{path.name} belongs to another search", str(folder))
        out[name] = data
    return out


def check_new_files(folder, workers, half, often):
    """The files of step 4 after a search. half: copies of the checkpoints of the first session. often: saves also during the search."""
    found = previous_copies(folder)
    if STAGE >= "4a" and half:
        expect("previous copies equal to the state between the sessions", {n: c.sha256(x) for n, x in found.items()}, {p.name: c.sha256_file(p) for p in Path(half).iterdir()})
        expect("number of previous copies", len(found), workers)
    elif not often: expect("previous copies after a single save", sorted(found), [])
    lock = [p.stat().st_size for p in Path(folder).glob("run.lock")]
    expect("size of run.lock", lock, [0] if STAGE >= "4b" else [])
    return len(found)


HISTORY_HEAD = "time\tworker\tsize\tuncovered\tfewest\tfewest_size\tswaps\trestarts"
HISTORY_HEAD_S3 = HISTORY_HEAD.replace("swaps", "steps")      # s3: the same numbers, named steps (review of 1.0.0, S14)


def check_history(folder, workers):
    """history.tsv of version 0.2.0 (stage s2): its header, then rows of `workers` workers, each with whole numbers or '-', in time order."""
    p = Path(folder) / "history.tsv"
    if not p.is_file(): raise Stop("difference", "history.tsv is missing", str(folder))
    lines = p.read_text(encoding="ascii").split("\n")
    head = HISTORY_HEAD_S3 if c.STAGES.index(STAGE) >= c.STAGES.index("s3") else HISTORY_HEAD
    if lines[0] != head or lines[-1] != "": raise Stop("difference", "history.tsv: header or last line end", str(folder))
    rows = [l.split("\t") for l in lines[1:-1] if not l.startswith("#")]
    last = -1.0
    for i in range(0, len(rows), workers):
        group = rows[i:i + workers]
        ok = len(group) == workers and all(len(r) == 8 and r[0] == group[0][0] and r[1] == str(n) and all(x == "-" or x.isdigit() for x in r[2:]) for n, r in enumerate(group))
        if not ok or float(group[0][0]) < last: raise Stop("difference", f"history.tsv: a bad group of rows at line {i + 2}", str(folder))
        last = float(group[0][0])
    if not rows: raise Stop("difference", "history.tsv has no row", str(folder))


def files(folder, workers, search=True):
    """search: a folder of the command search, False for a folder of the self-test."""
    # s2: the main thread of `search` writes history.tsv. The self-test runs its workers directly, without that thread, so it writes none:
    # there the file must be absent.
    history = c.STAGES.index(STAGE) >= c.STAGES.index("s2") and search
    if history: check_history(folder, workers)
    elif (Path(folder) / "history.tsv").exists(): raise Stop("difference", "history.tsv in a folder that should have none", str(folder))
    unknown = [p.name for p in Path(folder).iterdir() if not KNOWN_FILE.fullmatch(p.name) and not is_new_file(p.name) and not (history and p.name == "history.tsv")]
    if unknown: raise Stop("error", f"unknown files in the run folder: {unknown}", str(folder))
    cover = file_hashes(folder, "cover_")
    if workers > 1: cover = dict.fromkeys(cover, "not compared")               # several workers: the content depends on timing
    out = {"checkpoints": checkpoints(folder, workers), "near": file_hashes(folder, "near_"), "cover": cover}
    trace = file_hashes(folder, "trace_")
    return {**out, "trace": trace} if trace else out


def snapshot(folder, workers, half=None):
    """All compared fields of a search. half: copy of the checkpoints between two sessions."""
    out = {"log": observed(read_log(folder)), **files(folder, workers)}
    if STAGE >= "5a": expect("trace files named in the log", sorted((e["file"], e["session"]) for e in read_log(folder, new=True) if e["event"] == "trace_file"), [(name, 1) for name in out.get("trace", {})])      # no run has a trace and a resume
    return {**out, "half": checkpoints(half, workers)} if half else out


SELFTEST_FOLDERS = ["covsearch_stage5_selftest", "covsearch_stage6_selftest"]
CHANGED_PART = "covsearch_stage6_selftest"                # step 7: this part of the self-test uses --tie-age and has new starts


def selftest_snapshot(tmp):
    if allowed("new folder name"):                     # from commit 2a on: inside one folder that belongs to this self-test
        found = [p.name for p in Path(tmp).iterdir()]
        if len(found) != 1 or not re.fullmatch(r"covsearch_selftest_\d+_\d+", found[0]): raise Stop("error", f"temporary folder of the self-test: {found}")
        tmp = Path(tmp) / found[0]
    found = sorted(p.name for p in Path(tmp).iterdir())
    if found != SELFTEST_FOLDERS: raise Stop("error", f"temporary folder of the self-test: {found}")
    if STAGE >= "4a":                                  # many saves in each folder, and no lock
        for name in SELFTEST_FOLDERS: expect(f"{name}, previous copies", [sorted(previous_copies(Path(tmp) / name, one_run=False)), (Path(tmp) / name / "run.lock").exists()], [["worker_0.ckpt"], False])
    return {name: files(Path(tmp) / name, 1, search=False) for name in SELFTEST_FOLDERS}      # the self-test writes no history.tsv


def profile_snapshot(folder, output):
    """Output line and files of `profile`, without the times."""
    values = json.loads(output)
    for name in ("profile_seconds", "solve_seconds"): del values[name]
    return {"output": values, "files": {p.name: c.sha256_file(p) for p in sorted(Path(folder).iterdir())}}


PROFILE_COVERING = re.compile(r"profile\.csv\.cover_(\d+)_(\d+)\.txt")          # deleted point and dropped row


def profile_files(folder, new, old):
    """The covering files of `profile` from commit 3c on: one for each solved pair without a miss, named by its pair, and the
    stored covering among them. Returns copies without these files, for the comparison of all the rest."""
    new, old = copy.deepcopy(new), copy.deepcopy(old)
    lines = [line.split(",") for line in (Path(folder) / "profile.csv").read_text(encoding="ascii").splitlines()]
    column = lines[0].index("exact_misses")
    pairs = sorted((int(x[0]), int(x[1])) for x in lines[1:] if x[column] == "0")
    found = {name: new["files"].pop(name) for name in list(new["files"]) if PROFILE_COVERING.fullmatch(name)}
    expect("G21, pairs with a covering file", sorted(tuple(map(int, PROFILE_COVERING.fullmatch(name).groups())) for name in found), pairs)
    stored = old["files"].pop("profile.csv.cover.txt")
    expect("G21, files equal to the stored covering", sum(value == stored for value in found.values()), 1)
    return new, old, len(found)


# ---- allowed differences ---------------------------------------------------------------------

MEAN_UNCOVERED = {"X2": ["7.870130"], "X3": ["263.015306"], "G15": ["213.000000", "313.030612"]}      # results of step 2 (its report is in the private archive, reference/README.md). From step 3 on, fixed values
LONG = "X3L"                                           # from 4e on: X3 with the limit 200,704, the end that X3 had until 4d. It is compared with the stored X3


def until_the_new_end(s):
    """The part of the snapshot of G15 that 4e does not change: the first session. Its end, 100,352, is a whole number of groups."""
    events = s["log"]["workers"]["0"]
    first = next(n for n, e in enumerate(events) if e["event"] == "stop") + 1
    out = {k: v for k, v in s.items() if k not in ("checkpoints", "near")}
    return {**out, "log": {"workers": {"0": events[:first]}, "results": s["log"]["results"][:1]}, **({"exit": s["exit"][:1]} if "exit" in s else {})}


def split_allowed(run, new, old):
    """Copies of two snapshots without the values that may differ in this run, and the list of these values: (field, old, new)."""
    new, old, seen = copy.deepcopy(new), copy.deepcopy(old), []
    for row in allowed("changed value"):
        if (name := run.replace(LONG, "X3")) not in row["runs"].split(","): continue
        a, b = new["log"]["results"], old["log"]["results"]
        if len(a) != len(b): continue                  # reported by the comparison
        for x, y in zip(a, b): seen.append((row["field"], y.pop(row["field"]), x.pop(row["field"])))
        if STAGE >= "3a": expect(f"{run}, mean_uncovered", [s[2] for s in seen], MEAN_UNCOVERED[name][:len(a)])
    return new, old, seen


def real_options(build, program):
    """Compiler flags, definitions and linker options in the files that the build of this program uses (NMake Makefiles on Windows,
    Ninja on Linux). Not included: file names, libraries, and options that CMake adds only for its own work (/nologo, /Fo, /showIncludes ...)."""
    if not c.WINDOWS: return real_options_ninja(build, program)
    folder = Path(build) / "CMakeFiles" / f"{program}.dir"
    flags = dict(line.split(" = ", 1) for line in (folder / "flags.make").read_text(encoding="utf-8").splitlines() if " = " in line)
    link = [line for line in (folder / "build.make").read_text(encoding="utf-8").splitlines() if line.startswith(f" /out:{program}.exe ")]
    if len(link) != 1: raise Stop("error", f"{len(link)} link commands for {program}")
    names = ("/out:", "/implib:", "/pdb:", "/version:")
    return {"flags": flags["CXX_FLAGS"].split(), "definitions": sorted(x.removeprefix("-D") for x in flags["CXX_DEFINES"].split()),
            "linker": [x for x in link[0].split() if not x.startswith(names) and not x.endswith(".lib")]}


def real_options_ninja(build, program):
    """Linux: the same from build.ninja, for the compilation of src/main.cpp and the link of the program."""
    lines, blocks, name = (Path(build) / "build.ninja").read_text(encoding="utf-8").splitlines(), {}, None
    for line in lines:
        if line.startswith("build "): name = line.split(":", 1)[0][6:]; blocks[name] = {}
        elif line.startswith("  ") and " = " in line and name is not None: k, v = line.strip().split(" = ", 1); blocks[name][k] = v
        elif not line.strip(): name = None
    compiled, linked = blocks.get(f"CMakeFiles/{program}.dir/src/main.cpp.o"), blocks.get(program)
    if compiled is None or linked is None: raise Stop("error", f"no compilation of src/main.cpp or no link for {program} in build.ninja")
    words, linker = linked.get("LINK_FLAGS", "").split(), []
    for i, x in enumerate(words):      # the dependency file is CMake's own: -Wl,--dependency-file=... (GCC) or -Xlinker --dependency-file=... (Clang)
        if x.startswith("-Wl,--dependency-file=") or x.startswith("--dependency-file=") and i and words[i - 1] == "-Xlinker": continue
        if x == "-Xlinker" and i + 1 < len(words) and words[i + 1].startswith("--dependency-file="): continue
        linker.append(x)
    return {"flags": compiled["FLAGS"].split(), "definitions": sorted(x.removeprefix("-D") for x in compiled.get("DEFINES", "").split()), "linker": linker}


def recorded_options(text):
    """The field compiler_options in the form of real_options()."""
    found = re.fullmatch(r"\w+: (.*); definitions: (.*); linker: (.*)", text)
    if not found: raise Stop("difference", f"compiler_options has another form: {text}")
    return {"flags": found[1].split(), "definitions": sorted(found[2].split()), "linker": found[3].split()}


def expect(place, found, expected):
    if found != expected: raise Stop("difference", f"{place}: {found!r}, expected {expected!r}")


def same_option(found, value):
    """One option of the log against its text in the command."""
    if found is None: return float(value) == 0         # switched off
    if isinstance(found, bool): return found == (value != "0")
    if isinstance(found, list): return ",".join(found) == value
    if isinstance(found, (int, float)): return float(found) == float(value)
    return found == value or found.replace(".", "", 1).isdigit() and value.replace(".", "", 1).isdigit() and float(found) == float(value)      # decimal numbers are read as text


def groups_of_proposals(session, worker, begin):
    """Number of groups in annealing. A group has 1,024 proposals, and ends early when a covering is complete."""
    ends = [e["steps"] for e in session if e.get("worker") == worker and e["event"] in ("cover", "stop")]
    return sum(-(-(b - a) // 1024) for a, b in zip([begin] + ends, ends))


def check_new_fields(folder, command, facts):
    """The new fields of a log against facts known outside the program. command: list of arguments of the last session.
    facts: variant, commit, commit_state, source_tree_hash, executable_sha256, options (see real_options), inputs (name -> bytes, sha256)."""
    level, events, sessions = c.STAGES.index(STAGE), read_log(folder), []
    for e in events:
        if e["event"] == "start": sessions.append([])
        sessions[-1].append(e)
    options = {name[2:].replace("-", "_"): value for name, value in zip(command[2::2], command[3::2])}
    added = {r["commit"] for r in allowed("added option")}
    names = OPTIONS | ({"lowest_target"} if "3c" in added else set()) | ({"screen"} if "s1" in added else set())      # screen: screen_allowed.tsv, version 0.2.0
    annealing, before, total, sums = options.get("algo") == "sa", {}, {}, {}
    for number, session in enumerate(sessions, 1):
        start, result = session[0], session[-1]
        stops = sorted((e for e in session if e["event"] == "stop"), key=lambda e: e["worker"])
        place, last = f"{Path(folder).parent.name}, session {number}", number == len(sessions)
        expect(f"{place}, events", [result["event"], len(stops)], ["result", int(options["threads"])])
        if level >= c.STAGES.index("2b"):
            for name in ("commit", "commit_state", "source_tree_hash", "executable_sha256"): expect(f"{place}, {name}", start[name], facts[name])
            expect(f"{place}, program", start["program"], c.PROGRAM if level >= c.STAGES.index("s2") else c.OLD_PROGRAM)      # s2: the name OpenCovering
            for e in (start, result): expect(f"{place}, build_variant", e["build_variant"], facts["variant"])
            expect(f"{place}, input_files", start["input_files"], [{"option": o, "path": options[o], **facts["inputs"][Path(options[o]).name]} for o in ("child", "parent", "planes") if o in options])
            expect(f"{place}, compiler", c.expected_compiler() in start["compiler"], True)
            expect(f"{place}, OPT_EVAL in compiler_options", "OPT_EVAL" in start["compiler_options"], facts["variant"] == "optimized")
            expect(f"{place}, compiler_options", recorded_options(start["compiler_options"]), facts["options"])
        if level >= c.STAGES.index("2c"):
            expect(f"{place}, names of the options", set(start["options"]), names)
            if last and level >= c.STAGES.index("3a"): expect(f"{place}, command", start["command"], "".join(f" {x}" for x in command[2:]))
            expect(f"{place}, options_given", sorted(start["options_given"]), sorted(k for k in options if last or k != "resume"))
            for name, value in options.items():
                if last or name not in ("max_steps", "resume"): expect(f"{place}, option {name} = {start['options'][name]} for {value}", same_option(start["options"][name], value), True)
            limit = start["options"]["max_steps"]
            steps = [e["steps"] for e in stops]
            reasons = ["target" if 0 < e["smallest_cover"] <= int(options["target"]) else "steps" for e in stops]
            expect(f"{place}, requested_steps", [e["requested_steps"] for e in (*stops, result)], [limit] * (len(stops) + 1))
            expect(f"{place}, executed steps", [result["executed_steps_per_worker"], result["steps"]], [steps, sum(steps)])
            expect(f"{place}, stop reasons", [[e["stop_reason"] for e in stops], result["stop_reason_per_worker"]], [reasons, reasons])
            expect(f"{place}, stop_reason", result["stop_reason"], reasons[0] if len(set(reasons)) == 1 else "mixed")
            expect(f"{place}, steps after the limit", [r != "steps" or limit <= n < limit + (1024 if annealing and STAGE < "4e" else 1) for r, n in zip(reasons, steps)], [True] * len(steps))      # exact from 4e on
            rules = start["weight_rule_per_worker"]
            if annealing and allowed("null in annealing"): expect(f"{place}, weight rule in annealing", rules, None)
            else: expect(f"{place}, workers with a weight rule", len(rules), len(stops))
        if level >= c.STAGES.index("2d"):
            begins = [before.get(e["worker"], 0) for e in stops]
            if annealing: samples = [groups_of_proposals(session, e["worker"], n) for e, n in zip(stops, begins)]
            else: samples = [e["steps"] - n for e, n in zip(stops, begins)]                # one for each move
            expect(f"{place}, samples", [result["mean_uncovered_samples_per_worker"], result["mean_uncovered_samples"]], [samples, sum(samples)])
            expect(f"{place}, rule", result["mean_uncovered_rule"], "before_each_1024_proposals" if annealing else "before_each_move")
            expect(f"{place}, status", result["mean_uncovered_status"], "no_samples" if not sum(samples) else "session_only" if start["resumed"] else "ok")
            means = result["mean_uncovered_per_worker"]
            expect(f"{place}, null exactly without samples", [m is None for m in means], [n == 0 for n in samples])
            expect(f"{place}, means are positive", all(float(m) >= 1 for m in means if m is not None), True)
            if sum(samples): expect(f"{place}, total mean", abs(sum(float(m) * n for m, n in zip(means, samples) if n) / sum(samples) - float(result["mean_uncovered"])) < 2e-6, True)
            expect(f"{place}, unknown names in session_fields", set(start["session_fields"]) - set().union(*events), set())
        if level >= c.STAGES.index("4d"): expect(f"{place}, step_per_worker", start["step_per_worker"], [before.get(e["worker"], 0) for e in stops])
        if level >= c.STAGES.index("4c"):
            for n, value in enumerate(samples): total[n] = total.get(n, 0) + value
            for n, mean in enumerate(means): sums[n] = sums.get(n, 0) + (round(float(mean) * samples[n]) if mean is not None else 0)
            expect(f"{place}, samples of the run", [result["mean_uncovered_samples_per_worker_run"], result["mean_uncovered_samples_run"]], [list(total.values()), sum(total.values())])
            expect(f"{place}, means of the run", result["mean_uncovered_per_worker_run"], [f"{sums[n] / total[n]:.6f}" if total[n] else None for n in total])
            expect(f"{place}, mean of the run", result["mean_uncovered_run"], f"{sum(sums.values()) / sum(total.values()):.6f}" if sum(total.values()) else None)
            if last: check_states(folder, start, result, stops, sums, number)
        before = {e["worker"]: e["steps"] for e in stops}


def capacity(options, inputs):
    """Places for blocks: one more than the largest start, target or starting file."""
    sizes = [int(options["target"]), int(options["start"] or 0)]
    for f in inputs:
        if f["option"] in ("child", "parent"): sizes.append(sum(1 for line in Path(f["path"]).read_text(encoding="ascii").splitlines() if line.strip()))
    return max(sizes) + 1


def check_states(folder, start, result, stops, sums, sessions):
    """T1: the final state of every worker, and its previous copy, against all rules of section 1.4 of docs/CHECKPOINT_FORMAT.md and the log."""
    place, cap = Path(folder).parent.name, capacity(start["options"], start["input_files"])
    for e in stops:
        n = e["worker"]
        for path in (Path(folder) / f"worker_{n}.ckpt", Path(folder) / f"worker_{n}.ckpt.previous"):
            if not path.exists(): continue             # checkpoints() demands the file itself
            try:
                raw = checkpoint.container(path.read_bytes())
                s, texts = checkpoint.unpack(path.read_bytes())
            except checkpoint.Refused as why: raise Stop("difference", f"{path.name}: {why}", str(folder))
            expect(f"{place}, {path.name}, configuration", raw["configuration"], checkpoint.configuration(start["options"], start["input_files"]))
            expect(f"{place}, {path.name}, identity", raw["identity"], checkpoint.identity(start))
            expect(f"{place}, {path.name}, broken rules", checkpoint.broken(s, texts["configuration"], n, cap), [])
            expect(f"{place}, {path.name}, program file", texts["session"]["program_file"], [start["executable_sha256"]])
            if STAGE >= "4f" and start["options"]["algo"] == "sa": expect(f"{place}, {path.name}, version of the library", bool(re.fullmatch(c.MATH_LIBRARY, texts["session"]["math_library"][0])), True)
            if path.suffix != ".previous":
                expect(f"{place}, {path.name}, against the log", [s["step"], s["uncN"], s["uncSum"], s["sessions"], f"{s['pairEvals']}/{s['pairEvals'] + s['uncEvals']}", s["halvings"]],
                       [e["steps"], result["mean_uncovered_samples_per_worker_run"][n], sums[n], sessions, result["pair_evals_per_worker_run"][n], result["halvings_per_worker_run"][n]])


# ---- special comparisons ---------------------------------------------------------------------

def without(value, names):
    """A copy without the dictionary keys in `names`, at any depth."""
    if isinstance(value, dict): return {k: without(v, names) for k, v in value.items() if k not in names}
    if isinstance(value, list): return [without(v, names) for v in value]
    return value


def between_variants(plain, optimized):
    """Plain and optimized differ only in the fingerprint and in the counts of gain evaluations. The fingerprint differs because
    OPT_BULK records a bulk load of blocks as one mark; the moves are the same."""
    names = {"traj_hash_per_worker", "pair_evals_per_worker", "th"}
    return differences(without(plain, names), without(optimized, names), "variants")


def only_worker_0(s):
    """The part of a snapshot that belongs to worker 0. Totals of all workers are left out."""
    results = [{k: v[:1] for k, v in r.items() if k.endswith("_per_worker")} for r in s["log"]["results"]]
    return {"log": {"sessions": s["log"]["sessions"], "workers": {"0": s["log"]["workers"]["0"]}, "results": results},
            "checkpoints": {"worker_0.ckpt": s["checkpoints"]["worker_0.ckpt"]}, "near": {k: v for k, v in s["near"].items() if "_w0_" in k}}


def summary(s):
    """The fields kept in identity6.json, built in the same way as identity6.py did."""
    r = s["log"]["results"][-1]
    return {"covers": sorted([e["worker"], e["steps"], e["size"]] for w in s["log"]["workers"].values() for e in w if e["event"] == "cover"),
            "per": [[n, size, best] for n, (size, best) in enumerate(zip(r["size_per_worker"], r["best_uncovered_per_worker"]))],
            "abandons": r["abandons_per_worker"], "rescales": r["rescales_per_worker"], "hash": r["traj_hash_per_worker"],
            "switch": r["phase_switch_step_per_worker"], "pairs": r["pair_evals_per_worker"]}


def resumed(full, cut):
    """A run in two sessions against the uninterrupted run."""
    a, b = summary(full), summary(cut)
    for x in (a, b):
        if STAGE < "5c": x["covers"] = sorted(map(list, {tuple(e) for e in x["covers"]}))      # until then a finished worker repeats its last event
        del x["pairs"]                                                         # counted only since the resume
    lists = [{n: [e for e in w if e["event"] == "cover"] for n, w in s["log"]["workers"].items()} for s in (full, cut)] if STAGE >= "5c" else [{}, {}]      # all fields, in the same order
    return differences(a, b, "resumed") + differences(*lists, "resumed/cover events") + differences(full["checkpoints"], cut["checkpoints"], "resumed/checkpoints")


def without_repeats(stored):
    """5c: a stored record without the `cover` events that a finished worker repeats at the beginning of a session, and their number."""
    out, number = copy.deepcopy(stored), 0
    for worker, all_events in out["log"]["workers"].items():
        kept = []
        for e in all_events:
            if e["event"] == "cover" and kept and kept[-1]["event"] == "stop" and e == next((x for x in reversed(kept) if x["event"] == "cover"), None): number += 1
            else: kept.append(e)
        out["log"]["workers"][worker] = kept
    return out, number


def until_the_first_restart(s):
    """Step 7: the events of each worker before its first restart, without the end of the run. Every event says how many restarts came before it."""
    return {n: [e for e in w if e["event"] != "stop" and e["restarts"] == 0] for n, w in sorted(s["log"]["workers"].items())}


def first_changes(s, stored):
    """Step 7, for each worker: step of its last event before the first restart and of the first one after it, and of the first event that differs."""
    out = {}
    for n, w in sorted(s["log"]["workers"].items()):
        old = stored["log"]["workers"][n]
        other = next((i for i, (a, b) in enumerate(zip(w, old)) if a != b), None if len(w) == len(old) else min(len(w), len(old)))
        event = None if other is None else (w[other:] or old[other:])[0]
        out[n] = {"last_event_before": max([e["steps"] for e in w if not e["restarts"]], default=None), "first_event_after": min([e["steps"] for e in w if e["restarts"]], default=None),
                  "first_other_event": event and event["steps"], "restarts_there": event and event["restarts"]}
    return out


def fingerprints(s): return s["log"]["results"][-1]["traj_hash_per_worker"]
def restarts(s): return [w[-1]["restarts"] for _, w in sorted(s["log"]["workers"].items())]


# ---- tests of this program -------------------------------------------------------------------

def test_other_run(a, b):
    """Test 1: two runs of the same cell with another option must differ. a and b are snapshots."""
    found = differences(a, b)
    return differences(a, copy.deepcopy(a)) == [] and bool(found), f"{len(found)} differences"


def test_changed_weight(folder):
    """Test 2: one weight changed in memory. Exactly this field must be reported."""
    data = (Path(folder) / "worker_0.ckpt").read_bytes()
    changed = bytearray(data)
    at, size = layout(data)["weights"]
    if size < 4: raise Stop("error", "checkpoint without weights")
    struct.pack_into("<i", changed, at, struct.unpack_from("<i", data, at)[0] + 1)
    if STAGE >= "4c":                                  # the checksum must notice it too
        try: checkpoint.container(bytes(changed))
        except checkpoint.Refused as e:
            if e.field != "checksum": return False, str(e)
        else: return False, "the checksum did not change"
    found = differences(checkpoint_fields(data), checkpoint_fields(bytes(changed), sealed=False))
    return [f[0] for f in found] == ["/weights/sha256"], str([f[0] for f in found])


def test_changed_step(folder):
    """Test 3: one step count changed in memory. Exactly this value must be reported."""
    events = read_log(folder)
    changed = copy.deepcopy(events)
    [e for e in changed if e["event"] == "stop"][-1]["steps"] += 1
    found = differences(observed(events), observed(changed), "log")
    return len(found) == 1 and found[0][0].endswith("/steps"), str(found)


# ---- reference files -------------------------------------------------------------------------

def reference_text(value):
    """JSON with one line for each entry of the first level."""
    return "{\n" + ",\n".join(f"{json.dumps(k)}: {json.dumps(v, ensure_ascii=True, separators=(',', ':'))}" for k, v in value.items()) + "\n}\n"


if __name__ == "__main__": print(__doc__)
