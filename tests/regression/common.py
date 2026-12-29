# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Luiz Bizzio
# Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
"""Constants, records and stop rules shared by the regression scripts. Taken from the N3 scripts and adapted.

No script deletes, renames or overwrites a file. New files are opened in exclusive mode, lists are only extended.
A part runs once. After a stop, only the report runs. A new attempt needs a new authorization and another folder.
"""
import hashlib
import json
import os
import re
import subprocess
import threading
import time
from collections import namedtuple
from pathlib import Path

HERE = Path(__file__).resolve().parent                 # .../covering-search/tests/regression
REPOSITORY = HERE.parents[1]
# The name of the program, read from its only place, src/identity.hpp. Up to version 0.1.0 it was covsearch: programs of those
# versions (option --old of the step tests, stored runs) keep that name.
PROGRAM = __import__("re").search(r'^constexpr const char\* PROGRAM = "([a-z0-9_]+)";', (REPOSITORY / "src" / "identity.hpp").read_text(encoding="utf-8"), __import__("re").M)[1]
OLD_PROGRAM = "covsearch"
MATH = HERE.parents[2]
WORK = None                                            # set by set_work()

ENGINE_FILES = ("CMakeLists.txt", "src/cover_state.hpp", "src/exact.hpp", "src/main.cpp", "src/repair.hpp", "src/worker.hpp")      # must exist


def is_engine_file(path): return path == "CMakeLists.txt" or path.startswith(("src/", "cmake/"))      # everything that the build of the engine reads


COMPILER = "19.44.35230"                               # Windows: the version of cl. Linux: the version found by part prepare (expected_compiler)
WINDOWS = os.name == "nt"
EXE = ".exe" if WINDOWS else ""
MATH_LIBRARY = r"(ucrtbase\.dll [\d.]+|UCRT \(static, in the program file\)|glibc [\d.]+( \(static, in the program file\))?)"      # field math_library of a checkpoint: a DLL of Windows, the static UCRT (since 2026-12-28) or glibc
LINUX_COMPILERS = ("g++", "clang++")                    # Linux: OPENCOVERING_TEST_COMPILER names one of them; g++ if it is not set
WATCHDOG_SECONDS = 300
LIMIT_SECONDS = 30 * 60
MIN_FREE_BYTES = 2 * 10**9
AT_ONCE = 4

# Cells of the N3 protocol, section 3. `known` is the smallest known number of blocks, `lowest` the lowest authorized target.
Cell = namedtuple("Cell", "v k t known lowest target file blocks_in_file initial")
CELLS = {
    "65": Cell(65, 17, 3, 82, 83, 83, "seed_65_17.txt", 85, 84),
    "57": Cell(57, 13, 3, 136, 136, 136, "seed_57_13.txt", 155, 154),
    "76": Cell(76, 17, 3, 143, 143, 143, "seed_76_17.txt", 145, 144),
    "56": Cell(56, 13, 3, 133, 133, 133, "seed_57_13.txt", 155, 154),          # from a parent; 154 at most
    "64": Cell(64, 16, 3, 84, 84, 84, "ag3_4_keep50.txt", 84, 84),
    "85": Cell(85, 21, 3, 85, 85, 85, "pg3_4_keep50.txt", 85, 85),
    "26": Cell(26, 6, 3, 130, 130, 130, None, None, 130),
    "13": Cell(13, 4, 2, 13, 13, 13, None, None, 16),
}
BY_PARAMETERS = {(x.v, x.k, x.t): x for x in CELLS.values()}

# Programs, relative to <WORK>. m1 and m2 are built from the two changed copies.
PROGRAMS = {"plain": f"build/{PROGRAM}{EXE}", "optimized": f"build/{PROGRAM}_fast{EXE}",
            **{f"{u}_{v}": f"build_tests/{u}_{v}{EXE}" for u in ("u1_gains", "u2_limits", "u3_rules", "u5_resume_w0") for v in ("plain", "optimized")},
            "u4_deletion_checked": f"build_tests/u4_deletion_checked{EXE}",
            "m1_u1_gains_optimized": f"build_m1/u1_gains_optimized{EXE}", "m2_optimized": f"build_m2/{PROGRAM}_fast{EXE}"}

# scope "e": set E, the changed copy M2 and the verification. scope "full": all 128 program starts, 130 from 4e on.
SCOPES = {"e": ("prepare", "check", "e", "verify", "report"), "full": ("prepare", "check", "units", "e", "g", "refused", "verify", "report")}
STAGES = ("1", "2a", "2b", "2c", "2d", "2e", "3a", "3b", "3c", "4a", "4b", "4c", "4d", "4e", "4f", "4g", "4h", "5a", "5b", "5c", "6a", "6b", "6c", "6d", "6e", "7", "8a", "8b", "8c", "9a", "9b", "9c", "9d", "9e", "s1", "s2", "s3")      # the last commit of the plan that is contained in the tested engine. s1: the live screen of 0.2.0, after 9e also as text; s2: the name OpenCovering and the licence lines; s3: the corrections after the review of 1.0.0 (screen_allowed.tsv)


def set_work(path):
    global WORK
    WORK = Path(path).resolve()


def records_folder(): return WORK / "records"
def settings_of(work): return json.loads((Path(work) / "records" / "settings.json").read_text(encoding="ascii"))      # stage, scope and makes_second
def settings(): return settings_of(WORK)
def parts(): return SCOPES[settings()["scope"]]
def repo(): return WORK / "repo"                       # the exported commit
def inputs(): return WORK / "inputs"
def program_path(name): return WORK / PROGRAMS[name]
def expected_compiler(): return COMPILER if WINDOWS else json.loads((records_folder() / "environment.json").read_text(encoding="ascii"))["compiler"]
def run_folder(run, program): return WORK / "runs" / run / program
def half_folder(run, program): return WORK / "runs" / run / f"{program}_half"
def tmp_folder(run, program): return WORK / "tmp" / run / program


# ---- stops and records -----------------------------------------------------------------------

FAIL = ("difference", "invalid covering", "error", "watchdog")
OTHER = ("improvement", "precondition", "time limit")


class Stop(Exception):
    """Ends the work. kind is one of FAIL or OTHER."""
    def __init__(self, kind, message, detail=None):
        super().__init__(message)
        assert kind in FAIL + OTHER, kind
        self.kind, self.message, self.detail = kind, message, detail


LOCK = threading.Lock()


def utc(): return time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())
def sha256(data): return hashlib.sha256(data).hexdigest()
def sha256_file(path): return sha256(Path(path).read_bytes())


def write_new(path, data):
    """Write a file that does not exist yet. An existing file is an error, never overwritten."""
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "xb") as f: f.write(data if isinstance(data, bytes) else data.encode("utf-8"))


def write_new_json(path, value): write_new(path, json.dumps(value, indent=1, ensure_ascii=True) + "\n")


def record(name, **fields):
    """Add one line to records/<name>.jsonl."""
    with LOCK:
        with open(records_folder() / f"{name}.jsonl", "a", encoding="ascii", newline="\n") as f: f.write(json.dumps(fields, ensure_ascii=True) + "\n")


def records(name):
    path = records_folder() / f"{name}.jsonl"
    return [json.loads(line) for line in path.read_text(encoding="ascii").splitlines()] if path.exists() else []


def record_stop(stop, part): record("stops", utc=utc(), part=part, kind=stop.kind, message=stop.message, detail=stop.detail)


def git(repository, *args):
    r = subprocess.run(["git", "-C", str(repository), *args], capture_output=True, env=dict(os.environ, GIT_OPTIONAL_LOCKS="0"), stdin=subprocess.DEVNULL)
    if r.returncode: raise Stop("precondition", f"git {' '.join(args)}: {r.stderr.decode('utf-8', 'replace').strip()}")
    return r.stdout


# ---- parts -----------------------------------------------------------------------------------

class Budget:
    """Machine time of all parts together. Time between two parts does not count."""
    def __init__(self):
        self.used = sum(s["seconds"] for s in records("parts") if s["event"] == "end") if records_folder().exists() else 0.0
        self.begin = time.monotonic()

    def seconds(self): return time.monotonic() - self.begin

    def check(self):
        if self.used + self.seconds() > LIMIT_SECONDS: raise Stop("time limit", f"the total time passed {LIMIT_SECONDS // 60} minutes")


def begin_part(part):
    """Refuses a part that already began, that comes too early or that follows a stop."""
    if not records_folder().is_dir(): raise Stop("precondition", "<WORK> does not exist. The first part is prepare")
    seen = records("parts")
    if any(s["part"] == part for s in seen): raise Stop("precondition", f"part '{part}' already began once and is not repeated")
    if part == "report": return
    if part not in parts(): raise Stop("precondition", f"part '{part}' does not belong to scope '{settings()['scope']}'")
    if records("stops"): raise Stop("precondition", "the work was stopped. Only the report may run")
    before = parts()[parts().index(part) - 1]
    if not any(s["part"] == before and s["event"] == "end" for s in seen): raise Stop("precondition", f"part '{before}' did not end")


# ---- texts without personal paths ------------------------------------------------------------

def scrub(text):
    """Replace the folders of this computer by placeholders."""
    for path, name in ((WORK, "<WORK>"), (MATH, "<math>"), (Path.home(), "<home>")):
        for form in (str(path), str(path).replace("\\", "/"), str(path).replace("\\", "\\\\")):
            text = re.sub(re.escape(form), lambda _: name, text, flags=re.I)
    return text


def personal_paths(text):
    found = re.findall(r"(?i)[a-z]:[\\/]+users[\\/]+[^\\/\s]+", text)
    return found + ([Path.home().name] if re.search(r"(?i)[\\/]" + re.escape(Path.home().name) + r"(?=[\\/])", text) else [])
