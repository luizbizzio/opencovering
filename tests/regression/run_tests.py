# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Luiz Bizzio
# Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
"""CovSearch N4: the driver. FROM PART units ON, IT RUNS THE SEARCH PROGRAMS.

  python -I -B tests/regression/run_tests.py --work <WORK> --part prepare --stage <STAGE> --scope <SCOPE> [--second <FOLDER> | --make-second] --go
  python -I -B tests/regression/run_tests.py --work <WORK> --part <PART> --go

STAGE: the last commit of the plan that the tested engine contains: 1, 2a to 2e, 3a to 3c, 4a to 4h, 5a to 5c, 6a to 6e, 7, 8a to 8c, or 9a to 9e. It selects the rows of step2_allowed.tsv
to step7_allowed.tsv, and from 3c on every command gets --lowest-target.
FOLDER: from 7 on, the folder with the second references (S1_*.json, and for scope full G13_*.json), if they are not in the commit as tests/reference/step7.
The files are copied into <WORK>, with their hashes in records/hashes.json. From then on they are required: a missing or changed one is a failure (N4-07-01).
--make-second: only for the first run at stage 7 with scope full, which makes these references. It is compared with none, and its report says so.
SCOPE: "full" for all parts, or "e" for prepare, check, e, verify and report.

Parts, in this order, each one once, and each only with the author's authorization:
  prepare   checks, export of the last commit, builds, the two changed copies M1 and M2 (x64 prompt of the C++ tools)
  check     the whole list of commands
  units     the test programs U1 to U5, then U1 with the changed copy M1
  e         the N3 configurations and the self-test, then R01 with the changed copy M2
  g         additional configurations
  refused   commands that must be refused
  verify    all coverings, with two programs
  report    result, tables and new reference files, all in <WORK>/report; also after a stop

Without --go nothing is done. No file is deleted or overwritten. The first difference, error or unexpected covering stops
the work: no new program starts, and those in progress end by their own limits. There is no second attempt in one <WORK>.
"""
import ctypes
import hashlib
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import threading
import time
import traceback
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import commands
import common as c
import compare
import coverings
from common import Stop

BEGUN = []                                             # the part that this process has begun in <WORK>


def begin(part):
    c.record("parts", part=part, event="begin", utc=c.utc(), seconds=0.0)
    BEGUN.append(part)


# ---- prepare ---------------------------------------------------------------------------------

M_CHANGES = {      # one line of src/worker.hpp each, in wlsMove(): (text, changed text). Lines 631 and 680 of the imported file
    "m1": ("i64 g = M - m1[o] - L[o];", "i64 g = M - L[o];"),
    "m2": ("step + cfg.tenure + rng.below(4);", "step + cfg.tenure + 1 + rng.below(4);"),
}
BUILDS = [         # source folder, build folder, target (None: all), scopes
    ("repo", "build", None, "e full"), ("repo/tests", "build_tests", None, "full"),
    ("repo_m1/tests", "build_m1", "u1_gains_optimized", "full"), ("repo_m2", "build_m2", f"{c.PROGRAM}_fast", "e full"),
]


def committed_files():
    """Path -> blob of the last commit."""
    out = {}
    for entry in c.git(c.REPOSITORY, "ls-tree", "-r", "-z", "HEAD").decode("utf-8").split("\0"):
        if entry:
            head, path = entry.split("\t", 1)
            out[path] = head.split(" ")[2]
    return out


def check_repository():
    if c.git(c.REPOSITORY, "status", "--porcelain", "--untracked-files=all").strip(): raise Stop("precondition", "the repository has changes or new files. The tests run only from a commit")
    listed = committed_files()
    missing = [path for path in c.ENGINE_FILES if path not in listed]
    if missing: raise Stop("precondition", f"not in the commit: {missing}")
    return listed


def engine_files(folder): return {p.relative_to(folder).as_posix(): p.read_bytes() for p in Path(folder).rglob("*") if p.is_file() and c.is_engine_file(p.relative_to(folder).as_posix())}
def blob_name(data): return hashlib.sha1(b"blob %d\0" % len(data) + data).hexdigest()


def check_engine():
    """The engine files in <WORK> are exactly those of the tested commit."""
    known = json.loads((c.records_folder() / "engine_files.json").read_text(encoding="ascii"))
    if {path: blob_name(data) for path, data in engine_files(c.repo()).items()} != known: raise Stop("precondition", "the engine files are not those of the tested commit")


def tree_hash(folder):
    """SHA-256 of the sorted list of engine files with their SHA-256. Computed here without the build system, to check the log."""
    return c.sha256("".join(f"{c.sha256(data)}  {path}\n" for path, data in sorted(engine_files(folder).items())).encode())


def check_place():
    if c.WORK.exists(): raise Stop("precondition", "<WORK> already exists. Nothing in it was touched")
    if c.MATH == c.WORK or c.MATH in c.WORK.parents or not c.WORK.parent.is_dir(): raise Stop("precondition", "<WORK> must be a new folder in an existing folder outside math/")
    if shutil.disk_usage(c.WORK.parent).free < c.MIN_FREE_BYTES: raise Stop("precondition", "less than 2 GB free")


def check_tools():
    changed = [n for n in ("CL", "_CL_", "LINK", "_LINK_", "CXX", "CXXFLAGS", "LDFLAGS", "CMAKE_GENERATOR", "CMAKE_BUILD_TYPE") if os.environ.get(n)]
    if changed: raise Stop("precondition", f"variables that change the build are set: {changed}")
    if not c.WINDOWS: return check_tools_linux()
    if os.environ.get("VSCMD_ARG_TGT_ARCH") != "x64": raise Stop("precondition", "start this part in the x64 prompt of the Microsoft C++ tools")
    for tool in ("cl", "cmake", "nmake"):
        if not shutil.which(tool): raise Stop("precondition", f"{tool} not found")
    r = subprocess.run(["cl"], capture_output=True, stdin=subprocess.DEVNULL)
    found = re.search(r"\d+\.\d+\.\d+(\.\d+)?", (r.stderr + r.stdout).decode("utf-8", "replace"))
    if not found or not (found[0] + ".").startswith(c.COMPILER + "."): raise Stop("precondition", f"compiler {found and found[0]}, expected {c.COMPILER}")
    cmake = subprocess.run(["cmake", "--version"], capture_output=True, stdin=subprocess.DEVNULL).stdout.decode("utf-8", "replace").splitlines()[0]
    return {"compiler": found[0], "cmake": cmake}


def check_tools_linux():
    """Linux: GCC or Clang (OPENCOVERING_TEST_COMPILER, g++ if it is not set), CMake and Ninja. The version found is the expected one."""
    compiler = os.environ.get("OPENCOVERING_TEST_COMPILER", "g++")
    if compiler not in c.LINUX_COMPILERS: raise Stop("precondition", f"OPENCOVERING_TEST_COMPILER must be one of {c.LINUX_COMPILERS}")
    for tool in (compiler, "cmake", "ninja"):
        if not shutil.which(tool): raise Stop("precondition", f"{tool} not found")
    first = subprocess.run([compiler, "--version"], capture_output=True, stdin=subprocess.DEVNULL).stdout.decode("utf-8", "replace").splitlines()[0]
    found = re.search(r"\d+\.\d+\.\d+", first)
    if not found: raise Stop("precondition", f"no version in: {first}")
    cmake = subprocess.run(["cmake", "--version"], capture_output=True, stdin=subprocess.DEVNULL).stdout.decode("utf-8", "replace").splitlines()[0]
    return {"compiler": found[0], "compiler_command": compiler, "cmake": cmake}


def processor():
    if c.WINDOWS: return os.environ.get("PROCESSOR_IDENTIFIER", "unknown")
    try: return next((l.split(":", 1)[1].strip() for l in Path("/proc/cpuinfo").read_text().splitlines() if l.startswith("model name")), "unknown")
    except OSError: return "unknown"


def changed_source(name, data):
    """src/worker.hpp of M1 or M2. The text must stand once in the file, and in the function that makes a move."""
    old, new = M_CHANGES[name]
    text = data.decode("utf-8")
    if text.count(old) != 1 or old not in text[text.index("void wlsMove() {"):text.index("void saBatch(int n)")]: raise Stop("precondition", f"{name}: the line to change is not where the plan says")
    return text.replace(old, new).encode("utf-8")


def export(listed):
    """The commit, and the two changed copies with only the files that their builds need."""
    for path, blob in listed.items():
        data = c.git(c.REPOSITORY, "cat-file", "blob", blob)
        c.write_new(c.repo() / path, data)
        for name in M_CHANGES:
            if c.is_engine_file(path) or path.startswith("tests/engine/") or path == "tests/CMakeLists.txt":
                c.write_new(c.WORK / f"repo_{name}" / path, changed_source(name, data) if path == "src/worker.hpp" else data)


def make_inputs():
    data = c.repo() / "tests" / "data"
    for path in sorted(data.iterdir()): c.write_new(c.inputs() / path.name, path.read_bytes())
    first = [line for line in (data / "seed_57_13.txt").read_text(encoding="ascii").splitlines() if line.strip()][:6]
    c.write_new(c.inputs() / "planes_57.txt", "\n".join(first) + "\n")         # run G03: the first six blocks of the seed


def build(source, folder, target, commit):
    identity = []
    if c.settings()["stage"] >= "2b" and not source.endswith("/tests"):      # the export has no .git. The build compares its own files with this hash
        identity = [f"-DCOVSEARCH_COMMIT={commit}", f"-DCOVSEARCH_COMMIT_SOURCES={tree_hash(c.repo())}"]
    if c.WINDOWS: generator = ["-G", "NMake Makefiles"]
    else: generator = ["-G", "Ninja", "-DCMAKE_CXX_COMPILER=" + json.loads((c.records_folder() / "environment.json").read_text(encoding="ascii"))["compiler_command"]]
    steps = {"configure": ["cmake", "-S", str(c.WORK / source), "-B", str(c.WORK / folder), *generator, "-DCMAKE_BUILD_TYPE=Release", *identity],
             "build": ["cmake", "--build", str(c.WORK / folder)] + (["--target", target] if target else [])}
    for name, command in steps.items():
        r = subprocess.run(command, cwd=c.WORK, capture_output=True, stdin=subprocess.DEVNULL)
        c.write_new(c.records_folder() / "build" / f"{folder}_{name}.txt", r.stdout + b"\n---- error output ----\n" + r.stderr)
        if r.returncode: raise Stop("precondition", f"{name} of {folder} ended with exit code {r.returncode}")


def second_names(scope): return [f"{run}_{program}.json" for run in (("S1", "G13") if scope == "full" else ("S1",)) for program in ("optimized", "plain")]


def second_reference(stage, scope, folder, make):
    """Step 7: the content of the second references of S1 and G13, from <FOLDER> or from the commit. The old ones, n3 and step1, always stay in use too."""
    names = second_names(scope)
    if make and (stage != "7" or scope != "full" or folder): raise Stop("precondition", "--make-second belongs to the first run at stage 7 with scope full")
    if stage < "7":
        if folder: raise Stop("precondition", "--second belongs to stage 7 and later ones")
        return {}
    if make: return {}
    place = Path(folder) if folder else c.REPOSITORY / "tests" / "reference" / "step7"
    found = {name: (place / name).read_bytes() for name in names if (place / name).is_file()}
    if len(found) != len(names): raise Stop("precondition", "the second references are missing or not complete")
    return found


def required_second():
    """Names of the second references of this run: from the stage, the scope and the settings of part prepare. Never from the files that are there now (N4-07-01)."""
    s = c.settings()
    return [] if s["stage"] < "7" or s.get("makes_second") else second_names(s["scope"])


def second_hashes():
    """Names and hashes of the second references, as part prepare wrote them. A missing or damaged list is a failure (N4-07-02)."""
    try: known = json.loads((c.records_folder() / "hashes.json").read_text(encoding="ascii"))["second"]
    except (OSError, ValueError, KeyError, TypeError) as e: raise Stop("error", f"hashes.json of part prepare is missing or damaged, so the second references cannot be examined: {type(e).__name__}")
    if not isinstance(known, dict): raise Stop("error", "hashes.json of part prepare is damaged, so the second references cannot be examined: no list of them")
    return known


def read_second(name):
    """The content of a required second reference. It must be the file of part prepare."""
    known = second_hashes()
    path = c.WORK / "second" / name
    if name not in known: raise Stop("error", f"the second reference {name} is not in the records of part prepare")
    if not path.is_file(): raise Stop("error", f"the second reference {name} is missing. Part prepare had it")
    data = path.read_bytes()
    if c.sha256(data) != known[name]: raise Stop("error", f"the second reference {name} was changed since part prepare")
    return data


def second_problems():
    problems = []
    for name in required_second():
        try: read_second(name)
        except Stop as stop: problems.append(stop.message)
    return list(dict.fromkeys(problems))


def part_prepare(budget, stage, scope, folder=None, make=False):
    listed = check_repository()                        # everything up to here only reads
    second = second_reference(stage, scope, folder, make)
    check_place()
    tools = check_tools()
    c.WORK.mkdir(exist_ok=False)
    for name in ("records", "inputs", "runs", "units", "tmp"): (c.WORK / name).mkdir()
    c.write_new_json(c.records_folder() / "settings.json", {"stage": stage, "scope": scope, "makes_second": make})
    begin("prepare")
    for name, data in second.items(): c.write_new(c.WORK / "second" / name, data)
    export(listed)
    c.write_new_json(c.records_folder() / "engine_files.json", {path: blob for path, blob in listed.items() if c.is_engine_file(path)})
    check_engine()
    make_inputs()
    commit = c.git(c.REPOSITORY, "rev-parse", "HEAD").decode().strip()
    c.write_new_json(c.records_folder() / "environment.json", {
        "utc": c.utc(), "commit": commit, "stage": stage, "scope": scope, "system": platform.platform(),
        "processor": processor(), "hardware_threads": os.cpu_count(), "python": platform.python_version(), **tools})
    together([lambda job=job: build(*job[:3], commit) for job in BUILDS if scope in job[3].split()])
    budget.check()
    programs = sorted({p for r in list_of_runs() for p in r.programs})
    missing = [n for n in programs if not c.program_path(n).is_file()]
    if missing: raise Stop("precondition", f"not built: {missing}")
    c.write_new_json(c.records_folder() / "hashes.json", {
        "programs": {n: c.sha256_file(c.program_path(n)) for n in programs}, "second": {name: c.sha256(data) for name, data in second.items()}, "inputs": {p.name: c.sha256_file(p) for p in sorted(c.inputs().iterdir())}})


# ---- check, and the start of one program -----------------------------------------------------

def whole_list(): return commands.for_stage(commands.load(c.repo() / "tests" / "regression" / "runs.tsv"), c.settings()["stage"])


def list_of_runs():
    """The rows of the scope. Part check examines the whole list in every scope."""
    rows = whole_list()
    return rows if c.settings()["scope"] == "full" else [r for r in rows if r.set == "E" or r.label == "M2"]


def references(): return c.repo() / "tests" / "reference" / "n3"
def reference(run, program, folder="n3"): return compare.common(json.loads((references().parent / folder / f"{run}_{program}.json").read_text(encoding="ascii")))


def out_folder(row, program): return c.WORK / "units" / row.label / program if row.set == "U" or row.label == "M1" else c.run_folder(row.run, program)


def check_scripts():
    """The running scripts are those of the exported commit, and the engine files too."""
    check_engine()
    for path in sorted((c.repo() / "tests").rglob("*")):
        if path.is_file():
            here = c.REPOSITORY / path.relative_to(c.repo())
            if not here.is_file() or here.read_bytes() != path.read_bytes(): raise Stop("precondition", f"{path.relative_to(c.repo()).as_posix()} changed since part prepare")


def check_hashes(row, program):
    known = json.loads((c.records_folder() / "hashes.json").read_text(encoding="ascii"))
    if c.sha256_file(c.program_path(program)) != known["programs"][program]: commands.refuse(row, 8, f"the program {program} changed")
    for name, value in known["inputs"].items():
        if c.sha256_file(c.inputs() / name) != value: commands.refuse(row, 8, f"{name} changed")
    return known["programs"][program]


def part_check(budget):
    rows = list_of_runs()
    planned = commands.check_all(whole_list(), c.inputs(), references())
    for row in rows:
        for program in row.programs:
            if row.session == 1 and out_folder(row, program).exists(): commands.refuse(row, 7, "the output folder already exists")
            check_hashes(row, program)
    budget.check()
    c.write_new_json(c.records_folder() / "commands.json", planned)


STOPPED = threading.Event()


class Skipped(Exception):
    """Another job stopped the work before this program started."""


def execute(command, tmp):
    """Starts a program. Exit code None: ended by the watchdog."""
    try:
        r = subprocess.run(command, cwd=c.WORK, env=dict(os.environ, TMP=str(tmp), TEMP=str(tmp)), stdin=subprocess.DEVNULL, capture_output=True, timeout=c.WATCHDOG_SECONDS)
        return r.returncode, r.stdout, r.stderr
    except subprocess.TimeoutExpired as e: return None, e.stdout or b"", e.stderr or b""


def start(row, program, budget):
    """One program start with its checks and its record. Returns exit code, output and error output."""
    if STOPPED.is_set(): raise Skipped
    budget.check()
    rows = list_of_runs()
    commands.check_row(row, rows, c.inputs(), references())
    planned = json.loads((c.records_folder() / "commands.json").read_text(encoding="ascii"))
    if {"label": row.label, "program": program, "command": row.command} not in planned: commands.refuse(row, 1, "not in the checked list")
    out, tmp = out_folder(row, program), c.tmp_folder(row.run, program)
    if out.exists() != (row.session == 2): commands.refuse(row, 7, "the output folder already exists, or the one of the first session is missing")
    program_hash = check_hashes(row, program)
    if row.set == "U" or row.label in ("M1", "G21"): out.mkdir(parents=True, exist_ok=False)
    if row.session == 1: tmp.mkdir(parents=True, exist_ok=False)
    begin, clock = c.utc(), time.monotonic()
    code, output, errors = execute(commands.arguments(row.command, c.program_path(program), c.inputs(), out), tmp)
    seconds = round(time.monotonic() - clock, 3)
    c.write_new(c.records_folder() / "output" / f"{row.label}_{program}.txt", output + b"\n---- error output ----\n" + errors)
    c.record("runs", label=row.label, set=row.set, program=program, program_sha256=program_hash, command=row.command, begin=begin, seconds=seconds, exit=code, ended_by_watchdog=code is None)
    coverings.scan(out if out.exists() else tmp, f"{row.label}_{program}")
    if code is None: raise Stop("watchdog", f"{row.label}, {program}: ended after {c.WATCHDOG_SECONDS} s. This shows no defect")
    return code, output.decode("utf-8", "replace"), errors.decode("utf-8", "replace")


def together(jobs):
    """Run the jobs, at most four at the same time. Each job runs one program at a time. The first stop prevents new starts."""
    def guarded(job):
        try: job()
        except Skipped: return None
        except Stop as stop:
            STOPPED.set()
            return stop
        except Exception as e:
            STOPPED.set()
            return Stop("error", f"error inside the script: {type(e).__name__}: {e}", traceback.format_exc())
    with ThreadPoolExecutor(c.AT_ONCE) as pool: stops = [s for s in pool.map(guarded, jobs) if s]
    if stops:
        for stop in stops[1:]: c.record_stop(stop, "the same part")
        raise stops[0]


# ---- units -----------------------------------------------------------------------------------

LIBRARY_ENDS = 0xC0000409                              # exit code after a failed check of the C++ library: _STL_VERIFY, _invoke_watson, __fastfail
UNIT_LINES = {"U1": {"optimized": 50, "plain": 20}, "U2": 13, "U3": 5}         # result lines with a number of differences
NEEDED_UNEQUAL = 1000


def result_lines(output):
    out = []
    for line in output.splitlines():
        if line.startswith("{"):
            try: out.append(json.loads(line))
            except ValueError: raise Stop("error", f"result line is not JSON: {line[:200]}")
    return out


def evaluate(label, program, code, output, errors):
    """Meaning of one test program: (list of (finding, state), list of reasons why it is not informative). Stops on a difference or error."""
    where, tail = f"{label}, {program}", (errors.strip() or output.strip())[-600:]
    lines, defects, weak = result_lines(output), [], []
    if label == "U4_6":                                # expected until 6c: the checked library ends the program
        if not lines or lines[0].get("drawn_point") != 1 or "start begins" not in output: raise Stop("error", f"{where}: the test did not reach the case", tail)
        ended = "start ends" in output
        if code == LIBRARY_ENDS and not ended and "subscript out of range" in errors: return [("ASTRA-N1-01", "shown")], weak
        if code == 0 and ended and not errors.strip() and lines[-1].get("end") == "yes": return [("ASTRA-N1-01", "not shown")], weak
        raise Stop("error", f"{where}: exit code {code}, neither the expected message nor a normal end", tail)
    if code == 1 and lines: raise Stop("difference", f"{where}: {next((x['first'] for x in lines if x.get('first')), 'see output')}", [x for x in lines if x.get("differences")][:5])
    if code != 0 or errors.strip(): raise Stop("error", f"{where}: exit code {code}", tail)
    if not lines or lines[-1].get("end") != "yes" or any(x.get("differences", 0) for x in lines): raise Stop("error", f"{where}: incomplete output", tail)
    cases = [x for x in lines[:-1] if "differences" in x]
    if label in UNIT_LINES:
        expected = UNIT_LINES[label] if isinstance(UNIT_LINES[label], int) else UNIT_LINES[label][program.rsplit("_", 1)[1]]
        if len(cases) != expected: raise Stop("error", f"{where}: {len(cases)} result lines, expected {expected}")
    if label == "U1": weak = [f"{where}: {x['cell']}, {x['rule']}, {x['gain']}: {x['unequal_weights']} moves with unequal weights" for x in cases if x["unequal_weights"] < NEEDED_UNEQUAL]
    if label == "U3":
        found = [x["state"] for x in lines if x.get("finding") == "N1-13"]
        if len(found) != 1: raise Stop("error", f"{where}: no line for N1-13")
        defects = [("N1-13", found[0])]
        if not all(x.get("phases") for x in cases): raise Stop("error", f"{where}: a part does not say what it did")
        weak = [f"{where}: {x['part']}, {name}: 0" for x in cases for name, n in x["phases"].items() if n == 0]
    if label == "U4_1" and (lines[0].get("in_every_block") != "no" or "start ends" not in output): raise Stop("error", f"{where}: the control did not end normally", tail)
    if label == "U5":
        x = lines[0]
        wrong = x["wrong_other_w0"]
        if compare.STAGE >= "4c" and (x["accepted"] != "no" or not x["message"].startswith("checkpoint field configuration: w0 ")): raise Stop("difference", f"{where}: the file with another w0 was not refused because of w0", x)
        if x["accepted"] == "yes" and program.endswith("_plain") and wrong: raise Stop("difference", f"{where}: {wrong} wrong private counts in the plain program", x)
        shown = x["accepted"] == "yes" and (wrong > 0 or program.endswith("_plain"))
        defects = [("ASTRA-N1-07", "shown" if shown else "not shown")]
    return defects, weak


def known_defects():
    lines = (c.repo() / "tests" / "known_defects.tsv").read_text(encoding="utf-8").splitlines()
    names = lines[0].split("\t")
    rows = [dict(zip(names, line.split("\t"))) for line in lines[1:]]
    place, stage = c.STAGES.index, c.settings()["stage"]
    return {(r["finding"], r["program"]): "not shown" if r["corrected_in"] != "-" and place(stage) >= place(r["corrected_in"]) else r["state_now"] for r in rows}


def unit(row, program, budget):
    defects, weak = evaluate(row.label, program, *start(row, program, budget))
    c.record("units", label=row.label, program=program, differences=0)
    known = known_defects()
    for finding, state in defects: c.record("defects", finding=finding, label=row.label, program=program, state=state, expected=known.get((finding, program), "not in known_defects.tsv"))
    for text in weak: c.record("not_informative", part="units", text=text)


def part_units(budget):
    rows = list_of_runs()
    together([lambda row=row, p=p: unit(row, p, budget) for row in rows if row.set == "U" for p in row.programs])
    row = next(r for r in rows if r.label == "M1")
    code, output, errors = start(row, row.programs[0], budget)
    lines = result_lines(output)
    found = lines[-1].get("differences", 0) if lines and lines[-1].get("end") == "yes" else 0
    if code not in (0, 1) or errors.strip() or not lines: raise Stop("error", f"M1: exit code {code}", errors[-600:])
    c.record("mistakes", copy="M1", reported_by="U1", noticed=code == 1 and found > 0, seen=f"{found} differences")
    if not (code == 1 and found > 0): raise Stop("error", "U1 did not notice the changed copy M1")


# ---- searches --------------------------------------------------------------------------------

def search(rows, run, program, budget):
    """All sessions of one run. Returns the snapshot with the exit codes."""
    sessions = sorted((r for r in rows if r.run == run), key=lambda r: r.session)
    out, codes = c.run_folder(run, program), []
    for row in sessions:
        code, _, errors = start(row, program, budget)
        codes.append(code)
        if code not in (0, 3) or errors.strip(): raise Stop("error", f"{row.label}, {program}: exit code {code}", errors[-600:])
        if c.settings()["stage"] >= "2b" and row.session == len(sessions): check_new_fields(row, program, out)
        if row.session < len(sessions):                # state between the two sessions
            half = c.half_folder(run, program)
            half.mkdir(exist_ok=False)
            for path in sorted(out.glob("worker_*.ckpt")): shutil.copyfile(path, half / path.name)
    number = compare.check_new_files(out, sessions[-1].workers, c.half_folder(run, program) if len(sessions) > 1 else None, commands.options(sessions[-1], sessions[-1].command)["--checkpoint"] != "9999")
    if c.settings()["stage"] >= "4a": c.record("new_files", run=run, program=program, previous_copies=number, correct=True)
    return taken(rows, run, program, codes)


def check_new_fields(row, program, out):
    """The new fields of the log against the facts that the driver knows."""
    changed = program == "m2_optimized"
    facts = {"variant": "plain" if program == "plain" else "optimized", "commit": json.loads((c.records_folder() / "environment.json").read_text(encoding="ascii"))["commit"],
             "commit_state": "modified" if changed else "clean", "source_tree_hash": tree_hash(c.WORK / ("repo_m2" if changed else "repo")), "executable_sha256": check_hashes(row, program),
             "options": compare.real_options(c.program_path(program).parent, c.program_path(program).stem),
             "inputs": {p.name: {"bytes": p.stat().st_size, "sha256": c.sha256_file(p)} for p in c.inputs().iterdir()}}
    compare.check_new_fields(out, commands.arguments(row.command, c.program_path(program), c.inputs(), out), facts)
    c.record("new_fields", run=row.run, program=program, correct=True)


def taken(rows, run, program, codes=None):
    """Snapshot of a finished run."""
    row = next(r for r in rows if r.run == run)
    half = c.half_folder(run, program)
    s = compare.snapshot(c.run_folder(run, program), row.workers, half if half.exists() else None)
    target = c.CELLS[row.cell].lowest
    seen = [e["smallest_cover"] for w in s["log"]["workers"].values() for e in w if 0 < e["smallest_cover"] < target]
    if seen: raise Stop("improvement", f"{run}, {program}: the log names a covering with {min(seen)} blocks, but no file was found")
    return {"exit": codes or [r["exit"] for r in c.records("runs") if r["program"] == program and r["label"] in {x.label for x in rows if x.run == run}], **s}


def report(kind, run, program, found, against):
    """Record one comparison. A difference stops the work and names the first field."""
    c.record("comparisons", kind=kind, run=run, program=program, against=against, equal=not found, differences=len(found), first=found[0] if found else None)
    if found: raise Stop("difference", f"{kind}, {run}, {program} against {against}: {len(found)} differences, first at {found[0][0]}", {"first": found[0]})


def fields_of(stored): return {k: v for k, v in stored.items() if k in ("exit", "log", "checkpoints", "near", "cover", "half", "trace", "output", "files")}


def against_reference(kind, run, program, s, folder, name):
    """Compare with a stored record. Values that may differ are taken out and recorded. check_new_fields() examines them."""
    stored = fields_of(reference(run.replace(compare.LONG, "X3"), program, folder))
    if run == "G15" and compare.STAGE >= "4e": s, stored = compare.until_the_new_end(s), compare.until_the_new_end(stored)      # the rest is compared with X3
    if run == "C1" and compare.STAGE >= "5c":
        stored, number = compare.without_repeats(stored)
        compare.expect("C1, repeated cover events in the N3 record", number, 2)
        c.record("allowed_seen", run=run, program=program, field="repeated cover events", stored=number, now=0, changed=number != 0)
    new, old, seen = compare.split_allowed(run, s, stored)
    for field, before, now in seen: c.record("allowed_seen", run=run, program=program, field=field, stored=before, now=now, changed=before != now)
    report(kind, run, program, compare.differences(new, old), name)


def whole_run(full, cut, program):
    """T12: the values of the whole run after a resume, against the uninterrupted run."""
    if compare.STAGE < "4c": return []
    return compare.differences(compare.run_values(c.run_folder(full, program)), compare.run_values(c.run_folder(cut, program)), "whole run")


def compare_e(rows, run, program, s):
    if run == "X3" and compare.STAGE >= "4e":          # it ends at 200,000 now. X3L is compared with the record
        report("New end", run, program, compare.differences([w[-1]["steps"] for w in s["log"]["workers"].values()], [200000]), "limit of the command")
        return
    against_reference("A", run, program, s, "n3", "N3 record of the copy")
    row = next(r for r in rows if r.run == run)
    if row.stored != "-" and (program == "optimized" or row.programs == ["plain"]):
        stored = json.loads((c.repo() / "tests" / "reference" / "stage6" / "identity6.json").read_text(encoding="utf-8"))[row.stored]
        if run == "C1" and compare.STAGE >= "5c":      # the same two repeated events as in the N3 record: step5_allowed.tsv
            once = sorted(map(list, {tuple(e) for e in stored["covers"]}))
            compare.expect("C1, repeated cover events in the stage 6 record", len(stored["covers"]) - len(once), 2)
            stored = {**stored, "covers": once}
        report("B", run, program, compare.differences(compare.summary(s), stored), row.stored)
    if run in ("C1", "C2"):
        full = {"C1": "R08", "C2": "R19"}[run]
        report("C", run, program, compare.resumed(taken(rows, full, program), s) + whole_run(full, run, program), full)


def selftest(rows, program, budget):
    code, output, errors = start(next(r for r in rows if r.label == "S1"), program, budget)
    tmp = c.tmp_folder("S1", program)
    found = coverings.find(tmp)
    if found: coverings.improvement(found, f"S1_{program}")
    if code != 0 or errors.strip() or output.split() != ["selftest", "passed"]: raise Stop("error", f"self-test, {program}: exit code {code}", (output + errors)[-600:])
    new, old = compare.selftest_snapshot(tmp), reference("S1", program)["selftest"]
    if compare.STAGE < "7":
        report("A", "S1", program, compare.differences(new, old), "N3 record of the copy")
        return
    part = {compare.CHANGED_PART}                      # step7_allowed.tsv. Where the change begins: the step 7 tests (private archive)
    report("A", "S1", program, compare.differences(compare.without(new, part), compare.without(old, part)), "N3 record of the copy, without the part that uses --tie-age")
    found = compare.differences(new[compare.CHANGED_PART], old[compare.CHANGED_PART])
    c.record("changed_runs", run="S1", program=program, worker="0", differences=len(found))
    if not found: c.record("not_informative", part="e", text=f"S1, {program}: the part that uses --tie-age is equal to N3")
    against_second("S1", program, {"selftest": {compare.CHANGED_PART: new[compare.CHANGED_PART]}})


def against_second(run, program, found):
    """Step 7: all fields against the second reference. Only a run with --make-second has none."""
    name = f"{run}_{program}.json"
    if name not in required_second(): return
    stored = compare.common(json.loads(read_second(name)))
    report("Second reference", run, program, compare.differences(found, {k: v for k, v in stored.items() if k in found}), "record of step 7")


def test_the_comparison(first):
    """Before any result counts: three known differences must be reported."""
    for program in ("optimized", "plain"):
        folder = c.run_folder("R01", program)
        for name, (passed, seen) in (("1, other option", compare.test_other_run(first["R01", program], first["R13", program])),
                                     ("2, changed weight", compare.test_changed_weight(folder)), ("3, changed step count", compare.test_changed_step(folder))):
            c.record("comparison_tests", test=name, program=program, passed=passed, seen=seen[:500])
            if not passed: raise Stop("error", f"the comparison program did not report a known difference: test {name}, {program}")


def part_e(budget):
    rows, first = list_of_runs(), {}
    jobs = {(r.run, p): None for r in rows if r.set == "E" and r.label != "S1" for p in r.programs}

    def keep(run, program): first[run, program] = search(rows, run, program, budget)
    together([lambda run=run, p=p: keep(run, p) for run, p in jobs if run in ("R01", "R13")])
    test_the_comparison(first)
    for (run, program), s in sorted(first.items()): compare_e(rows, run, program, s)

    def one(run, program): compare_e(rows, run, program, search(rows, run, program, budget))
    together([lambda p=p: selftest(rows, p, budget) for p in ("optimized", "plain")] + [lambda run=run, p=p: one(run, p) for run, p in jobs if run not in ("R01", "R13", "C1", "C2")])
    together([lambda run=run, p=p: one(run, p) for run, p in jobs if run in ("C1", "C2")])
    if compare.STAGE >= "4e": report("New end", "X3", "plain", compare.between_variants(taken(rows, "X3", "plain"), taken(rows, "X3", "optimized")), "optimized")
    count = {kind: sum(x["kind"] == kind for x in c.records("comparisons")) for kind in "ABC"}
    if count != commands.COMPARISONS: raise Stop("error", f"unexpected number of comparisons: {count}")

    found = compare.differences(search(rows, "M2", "m2_optimized", budget), fields_of(reference("R01", "optimized")))
    c.record("mistakes", copy="M2", reported_by="R01 of set E", noticed=bool(found), seen=f"{len(found)} differences")
    if not found: raise Stop("error", "the comparison did not notice the changed copy M2")


# ---- set G -----------------------------------------------------------------------------------

EQUAL_TO = {"G12": "R01", "G17": "R01", "G18": "R01", "G20": "R01", "G19": "G16"}      # all fields, except files of --trace
DIFFERS_FROM = {"G01": "X5", "G03": "R01", "G04": "X4", "G06": "G05", "G08": "G07", "G09": "R01", "G10": "G09", "G11": "R02", "G14": "R01"}      # fingerprint


def changed_g13(program, s):
    """Step 7: until its first restart, each worker must have the events of step 1. The whole run is compared with the second reference."""
    old = fields_of(reference("G13", program, "step1"))
    report("G reference", "G13", program, compare.differences(compare.until_the_first_restart(s), compare.until_the_first_restart(old)), "record of step 1, until the first restart of each worker")
    for worker, x in compare.first_changes(s, old).items():
        c.record("changed_runs", run="G13", program=program, worker=worker, **x)
        if x["first_other_event"] is not None and not x["restarts_there"]: raise Stop("difference", f"G13, {program}, worker {worker}: another event before the first restart", x)
    if all(x["first_other_event"] is None for x in c.records("changed_runs") if x["run"] == "G13" and x["program"] == program): c.record("not_informative", part="g", text=f"G13, {program}: no event differs from step 1")
    against_second("G13", program, s)


def one_g(rows, run, budget):
    both = {}
    for program in ("optimized", "plain"):
        if run == "G21":
            code, output, errors = start(next(r for r in rows if r.run == run), program, budget)
            if code != 0 or errors.strip(): raise Stop("error", f"G21, {program}: exit code {code}", errors[-600:])
            both[program] = compare.profile_snapshot(c.run_folder(run, program), output)
            new, old = both[program], fields_of(reference(run, program, "step1"))
            if compare.allowed("new file names"):
                new, old, number = compare.profile_files(c.run_folder(run, program), new, old)
                c.record("allowed_seen", run=run, program=program, field="covering files", stored=1, now=number, changed=number != 1)
            report("G reference", run, program, compare.differences(new, old), "record of step 1")
            continue
        s = both[program] = search(rows, run, program, budget)
        if run == "G13" and compare.STAGE >= "7": changed_g13(program, s)
        else: against_reference("G reference", run, program, s, "step1", "record of step 1")
        if run in EQUAL_TO: report("G equals", run, program, compare.differences(compare.without(s, {"trace"}), taken(rows, EQUAL_TO[run], program)), EQUAL_TO[run])
        if run == "G15": report("G equals", run, program, compare.resumed(taken(rows, "X3", program), s) + whole_run("X3", "G15", program), "X3")
        if run == "G16": report("G equals", run, program, compare.differences(compare.only_worker_0(taken(rows, "R01", program)), compare.only_worker_0(s)), "worker 0 of R01")
        if run == "G12" and "trace" not in s: raise Stop("error", f"G12, {program}: no trace file")
        if run == "G18" and not any(e["event"] == "progress" for e in compare.read_log(c.run_folder(run, program))): c.record("not_informative", part="g", text=f"G18, {program}: no progress event")
        if run == "G05" and not any(compare.restarts(s)): c.record("not_informative", part="g", text=f"G05, {program}: no restart")
        if run == "G13" and not all(compare.restarts(s)): c.record("not_informative", part="g", text=f"G13, {program}: restarts {compare.restarts(s)}")
    report("G variants", run, "plain", compare.between_variants(both["plain"], both["optimized"]), "optimized")


def part_g(budget):
    rows = list_of_runs()
    names = list(dict.fromkeys(r.run for r in rows if r.set == "G"))
    together([lambda: one_g(rows, "G16", budget)])     # G19 is compared with it
    together([lambda run=run: one_g(rows, run, budget) for run in names if run not in ("G16", "G18")])
    one_g(rows, "G18", budget)                         # alone and last: it saves very often
    for run, other in DIFFERS_FROM.items():
        for program in ("optimized", "plain"):
            differs = compare.fingerprints(taken(rows, run, program)) != compare.fingerprints(taken(rows, other, program))
            c.record("differs", run=run, program=program, other=other, reached=differs)
            if not differs: c.record("not_informative", part="g", text=f"{run}, {program}: same fingerprints as {other}")


# ---- refused commands ------------------------------------------------------------------------

def refused(row, program, budget):
    code, output, errors = start(row, program, budget)
    out, text = out_folder(row, program), commands.REFUSED[row.label]
    good = code == 1 and text in errors and not output.strip() and not out.exists() and not any(c.tmp_folder(row.run, program).iterdir())
    c.record("refused", label=row.label, program=program, exit=code, message=c.scrub(errors.strip())[:300], refused=good)
    if not good: raise Stop("difference", f"{row.label}, {program}: not refused as expected, exit code {code}", {"expected": text, "error output": errors[-600:]})


def part_refused(budget): together([lambda row=row, p=p: refused(row, p, budget) for row in list_of_runs() if row.set == "F" for p in row.programs])


# ---- verify ----------------------------------------------------------------------------------

def part_verify(budget):
    paths = coverings.find(c.WORK / "runs") + coverings.find(c.WORK / "units")
    distinct = {}
    for path in paths:
        p = coverings.parameters(path)
        if p[3] < coverings.lowest(p): raise Stop("error", "a covering that the runs should have stopped at", path.relative_to(c.WORK).as_posix())
        distinct.setdefault((*p, c.sha256_file(path)), []).append(path)
    for t in (3, 2):                                   # the programs are tested before their answers count
        available = [key for key in distinct if key[2] == t]
        if not available: raise Stop("precondition", f"no covering with t = {t} was written, so its programs cannot be tested")
        coverings.test_rejection(distinct[min(available, key=lambda key: (key[3], key))][0])

    def job(item):
        key, same = item
        budget.check()
        answers, valid = coverings.check(same[0])
        c.record("coverings", v=key[0], k=key[1], t=key[2], blocks=key[3], sha256=key[4], files=len(same), example=same[0].relative_to(c.WORK).as_posix(), valid=valid, **answers)
        return valid, same[0]

    with ThreadPoolExecutor(8) as pool: results = list(pool.map(job, sorted(distinct.items())))
    bad = [p.relative_to(c.WORK).as_posix() for valid, p in results if not valid]
    if bad: raise Stop("invalid covering", f"{len(bad)} files rejected", bad)
    print(f"{len(paths)} files, {len(distinct)} different coverings, all accepted by two programs")


# ---- report ----------------------------------------------------------------------------------

def decide():
    """Pass, Fail or Incomplete, with the reasons."""
    stops = c.records("stops")
    if stops:
        reasons = [f"{s['kind']} in part '{s['part']}': {s['message']}" for s in stops]
        if any(s["kind"] in c.FAIL for s in stops): return "FAIL", reasons
        if any(s["kind"] == "improvement" for s in stops): return "STOPPED, unexpected covering (no pass)", reasons
        return "INCOMPLETE", reasons
    if second_problems(): return "FAIL", second_problems()
    missing, compared = [], c.records("comparisons")
    ended = {s["part"] for s in c.records("parts") if s["event"] == "end"}
    missing += [f"part '{p}' did not end" for p in c.parts()[:-1] if p not in ended]
    full, stage = c.settings()["scope"] == "full", c.settings()["stage"]
    expected = {**commands.COMPARISONS, **({"G equals": 14, "G variants": 21, "G reference": 42} if full else {})}      # 7 runs x 2 variants; G01 to G21
    if required_second(): expected["Second reference"] = len(required_second())      # S1 and G13 in two variants
    if stage >= "4e": expected["New end"] = 3                                  # X3: both variants, and one against the other
    for kind, n in expected.items():
        equal = sum(x["kind"] == kind and x["equal"] for x in compared)
        if equal != n: missing.append(f"{equal} of {n} comparisons '{kind}' are equal")
    if full: counts = {"runs": 128, "units": 10, "comparison_tests": 6, "mistakes": 2, "refused": 16, "verifier_tests": 2, "defects": len(known_defects())}
    else: counts = {"runs": 57, "comparison_tests": 6, "mistakes": 1, "verifier_tests": 2}
    if stage >= "2b": counts["new_fields"] = 91 if full else 51                # every search run: set E 50, M2 1, set G 40
    if stage >= "2d": counts["allowed_seen"] = 8 if full else 4                # X2, X3 and G15 (two sessions, two results) in two variants
    if stage >= "3c" and full: counts["allowed_seen"] += 2                     # the covering files of G21
    if stage >= "4a": counts["new_files"] = 91 if full else 51                 # the same runs as new_fields
    if stage >= "4e":                                                          # X3L in two variants. Of G15 only the first session is compared with its record
        for name in ("runs", "new_fields", "new_files"): counts[name] += 2
        if full: counts["allowed_seen"] -= 2
    if stage >= "7": counts["changed_runs"] = 10 if full else 2                # S1 in two variants; G13: four workers in two variants
    if stage >= "5c": counts["allowed_seen"] += 2                              # C1 in two variants
    for name, n in counts.items():
        if len(c.records(name)) != n: missing.append(f"{len(c.records(name))} of {n} records '{name}'")
    if not c.records("coverings") or not all(x["valid"] for x in c.records("coverings")): missing.append("verification of the coverings")
    missing += [f"known defect {x['finding']}, {x['program']}: {x['state']}, expected {x['expected']}" for x in c.records("defects") if x["state"] != x["expected"]]
    missing += [f"not informative: {x['text']}" for x in c.records("not_informative")]
    return ("INCOMPLETE", missing) if missing else ("PASS", [f"all conditions of section 8.8 of the plan that belong to scope '{c.settings()['scope']}' are met"])


def table(rows):
    columns = list(dict.fromkeys(k for r in rows for k in r))
    return "".join("\t".join(str(x) for x in line) + "\n" for line in [columns] + [[json.dumps(r[k]) if isinstance(r.get(k), (list, dict)) else r.get(k, "") for k in columns] for r in rows])


def text_of(result, reasons):
    path = c.records_folder() / "environment.json"
    environment = json.loads(path.read_text(encoding="ascii")) if path.exists() else {}
    compared = c.records("comparisons")
    lines = [f"# CovSearch N4: result, engine at stage {environment.get('stage')}, scope {environment.get('scope')}", "", "| Field | Value |", "|---|---|", f"| Date | {c.utc()} |", f"| Result | **{result}** |", f"| Commit | `{environment.get('commit', 'unknown')}` |",
             "| Plan | N4_PLAN.md in the author's research records (not public), section 8 |", "| Preparation | Written by run_tests.py. Scripts AI-assisted (Anthropic Claude). No human review |", "", "**Reasons**", ""]
    lines += [f"- {r}" for r in reasons]
    lines += ["", "## Numbers", "", "| Item | Number |", "|---|---:|", f"| Program starts | {len(c.records('runs'))} |"]
    new_end, made = environment.get("stage", "") >= "4e", (c.records_folder() / "settings.json").exists() and c.settings().get("makes_second")
    second = (c.records_folder() / "settings.json").exists() and required_second()
    lines += [f"| Equal comparisons, {kind} | {sum(x['kind'] == kind and x['equal'] for x in compared)} |" for kind in ("A", "B", "C", *(["New end"] if new_end else []), "G reference", *(["Second reference"] if second else []), "G equals", "G variants")]
    lines += [f"| Different coverings accepted by two programs | {sum(x['valid'] for x in c.records('coverings'))} of {len(c.records('coverings'))} |"]
    lines += ["", "A: against the N3 record. B: against the stage 6 record. C: resumed against uninterrupted. G reference: against the record of step 1."]
    if environment.get("stage", "") >= "7": lines += ["", "G13, from stage 7 on: each worker is compared with the record of step 1 until its first restart. S1: the part of the self-test that uses --tie-age is left out of A. The table changed_runs.tsv names both. Second reference: that part of S1, and the whole run G13, against the records of step 7."]
    if made: lines += ["", "**This run was started with --make-second. It makes the second references and was compared with none.**"]
    if new_end: lines += ["", "New end: X3 ends exactly at its limit. In A, the run X3L with the limit 200,704 stands for it. Of G15, the first session is compared with step 1, and the whole run with X3."]
    names = [f"`{r['place']}.{r['field']}`" for r in compare.allowed("new field") if r["place"] not in ("error", "below_lowest_target", "save_problem") and r["runs"] != "none"]
    other = [f"{r['place']}, {r['field']}: {r['kind']} ({r['runs']})" for r in compare.allowed("null in annealing") + compare.allowed("added option") + compare.allowed("new file names") + compare.allowed("new file") + compare.allowed("new event") + compare.allowed("removed event") + compare.allowed("changed meaning") + compare.allowed("changed place")]
    lines += ["", "## Allowed differences", "", f"The lists are step2_allowed.tsv to step7_allowed.tsv. The stages 8a to 9e add none. New fields: {', '.join(names) or 'none'}.", "", f"Other rows that apply: {'; '.join(other) or 'none'}.", "", f"Runs whose new fields agree with facts known outside the program: {len(c.records('new_fields'))}.", ""]
    lines += ["| Run | Program | Field | Stored | Now |", "|---|---|---|---:|---:|"] + [f"| {x['run']} | {x['program']} | `{x['field']}` | {x['stored']} | {x['now']} |" for x in c.records("allowed_seen")]
    if c.records("new_files"): lines += ["", f"Runs whose new files were examined: {len(c.records('new_files'))}. With previous copies: {', '.join(sorted({x['run'] for x in c.records('new_files') if x['previous_copies']})) or 'none'}, and the self-test."]
    lines += ["", "## Known defects", "", "| Finding | Program | State |", "|---|---|---|"]
    lines += [f"| {x['finding']} | {x['program']} | {x['state']} |" for x in c.records("defects")]
    lines += ["", "## Machine time", "", "Not a benchmark.", "", "| Part | Seconds |", "|---|---:|"] + [f"| {s['part']} | {s['seconds']} |" for s in c.records("parts") if s["event"] == "end"]
    lines += ["", "## Environment", ""] + [f"- {k}: {v}" for k, v in environment.items()]
    lines += ["", "## Limits", "", "The result covers these configurations, one seed, one compiler and one computer. U1 shows that the gain of the chosen move is right, not that no better move was missed."]
    return "\n".join(lines) + "\n"


def part_report(budget):
    folder = c.WORK / "report"
    if folder.exists(): raise Stop("precondition", "the folder report exists. Nothing in it was touched")
    result, reasons = decide()
    out = {"REPORT.md": text_of(result, reasons)}
    for name in ("runs", "units", "defects", "comparisons", "differs", "mistakes", "refused", "coverings", "not_informative", "new_fields", "new_files", "allowed_seen", "changed_runs"):
        if c.records(name): out[f"{name}.tsv"] = table(c.records(name))
    if result == "PASS" and c.settings()["scope"] == "full":      # the compared fields of set G, as in step 1
        rows = list_of_runs()
        for run in dict.fromkeys(r.run for r in rows if r.set == "G"):
            for program in ("optimized", "plain"):
                if run == "G21": fields = compare.profile_snapshot(c.run_folder(run, program), (c.records_folder() / "output" / f"G21_{program}.txt").read_text(encoding="utf-8").split("\n---- error output ----\n")[0])
                else: fields = taken(rows, run, program)
                out[f"reference/{run}_{program}.json"] = compare.reference_text({"run": run, "variant": program, "commands": [r.command for r in rows if r.run == run], **fields})
    if result == "PASS" and c.settings()["scope"] == "full" and c.settings()["stage"] >= "7":
        for program in ("optimized", "plain"):
            part = compare.selftest_snapshot(c.tmp_folder("S1", program))[compare.CHANGED_PART]
            out[f"reference/S1_{program}.json"] = compare.reference_text({"run": "S1", "variant": program, "commands": [r.command for r in whole_list() if r.label == "S1"], "selftest": {compare.CHANGED_PART: part}})
    out = {name: c.scrub(text) for name, text in out.items()}
    found = [name for name, text in out.items() if c.personal_paths(text)]
    if found: raise Stop("error", f"a personal path is left in: {found}. Nothing was written")
    for name, text in out.items(): c.write_new(folder / name, text)
    print(f"{result}\n" + c.scrub("\n".join(reasons)))


# ---- main ------------------------------------------------------------------------------------

BODIES = {"prepare": part_prepare, "check": part_check, "units": part_units, "e": part_e, "g": part_g, "refused": part_refused, "verify": part_verify, "report": part_report}


def main():
    a = sys.argv[1:]
    folder, make = None, False
    if len(a) == 11 and a[8] == "--second": folder = a[9]; del a[8:10]
    if len(a) == 10 and a[8] == "--make-second": make = True; del a[8]
    good = len(a) in (5, 9) and a[0] == "--work" and a[2] == "--part" and a[3] in BODIES and a[-1] == "--go" and (len(a) == 9) == (a[3] == "prepare")
    if good and a[3] == "prepare": good = a[4] == "--stage" and a[5] in c.STAGES and a[6] == "--scope" and a[7] in c.SCOPES
    if not good:
        print(__doc__ + "\nNothing was done.")
        return 2
    c.set_work(a[1])
    part = a[3]
    try:
        if os.name == "nt": ctypes.windll.kernel32.SetErrorMode(0x0001 | 0x0002 | 0x8000)       # no error window of the system; inherited by the programs
        budget = c.Budget()
        if part != "prepare":
            c.begin_part(part)
            check_scripts()
            begin(part)
            compare.STAGE = commands.STAGE = c.settings()["stage"]
        BODIES[part](budget, *((a[5], a[7], folder, make) if part == "prepare" else ()))
        c.record("parts", part=part, event="end", utc=c.utc(), seconds=round(budget.seconds(), 1))
        print(f"part '{part}' ended without a stop")
        return 0
    except Stop as stop: problem = stop
    except Exception: problem = Stop("error", "error inside the script", traceback.format_exc())
    if BEGUN:
        c.record_stop(problem, part)                   # a refused start only prints: it leaves an existing <WORK> untouched
    print(f"STOP ({problem.kind}): {problem.message}" + (f"\n{json.dumps(problem.detail)[:2000]}" if problem.detail else ""))
    return 1


if __name__ == "__main__": sys.exit(main())
