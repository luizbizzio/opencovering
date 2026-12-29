# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Luiz Bizzio
# Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
"""Tests that run on Windows and on Linux with the same rules. Written on 2026-12-28 for version 1.0.0.

    python -I -B tests/portable/portable_tests.py --build <BUILD> --work <WORK> --go

<BUILD> holds opencovering and opencovering_fast (with .exe on Windows). <WORK> is a new folder. Standard library only.
Without --go nothing is done. No file is deleted or overwritten outside <WORK>.

Groups, both variants each:
  same      eight fixed runs with one worker and --max-steps: trajectory hash, steps, exit code and the hash of every
            covering and near-covering file equal those in tests/reference/portable/fixed_runs.json (Windows, MSVC)
  selftest  the self-test of the program
  resume    a run stopped by a signal (Ctrl+Break on Windows, SIGINT or SIGTERM on Linux) and resumed ends as the run
            without a break: the same trajectory hash, steps and files
  damaged   a damaged, cut or empty checkpoint, and a damaged input file: refused with exit code 1; nothing changed but
            the log, which gets one error event that names the reason
  lock      a second start in a folder in use, and a lock held by another process: refused, nothing changed
  verify    both verifiers accept the coverings and refuse a covering without one block or with a wrong point
  readme    the two examples of the README, with their commands, and both verifiers on their coverings (optimized only;
            shown as skipped for the plain variant)
  names     a folder name in UTF-8; on Linux also an argument that is not UTF-8 (refused)
  screen    Linux only: the live screen in a pseudo terminal, and the block of a reached target
  review    one test for each defect corrected after the review of 1.0.0 (B1, B2, S1, S3 to S14, the printed verifier
            commands): each failed with the programs, verifiers, report and generator before the correction

<WORK>/fixed_runs_found.json holds what group same found, so that two systems can be compared directly, also for annealing.
Exit code 0 if every test passed, 1 if one failed, 2 for a wrong command.
"""
import hashlib
import json
import os
import platform
import re
import shutil
import signal
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
DATA = REPO / "tests" / "data"
VERIFY = REPO / "tests" / "verification"
REFERENCE = REPO / "tests" / "reference" / "portable" / "fixed_runs.json"
WINDOWS = os.name == "nt"
EXE = ".exe" if WINDOWS else ""
VARIANTS = {"plain": "opencovering", "optimized": "opencovering_fast"}
TIMEOUT = 300

# The fixed runs. The reference was made with these commands; do not change them without a new reference.
C18 = ["--v", "18", "--k", "7", "--t", "3", "--init", "random", "--start", "42", "--target", "32"]
C13 = ["--v", "13", "--k", "4", "--t", "2", "--init", "random", "--start", "16", "--target", "13"]
FIXED = {
    "wls_t3_c8": C18 + ["--max-steps", "300000", "--seed", "3"],
    "wls_t2": C13 + ["--max-steps", "40000", "--seed", "77"],
    "wls_child": ["--v", "57", "--k", "13", "--t", "3", "--child", "<DATA>/seed_57_13.txt", "--target", "136", "--max-steps", "200000", "--seed", "2"],
    "wls_nw": C18 + ["--max-steps", "200000", "--seed", "4", "--portfolio", "nw"],
    "wls_u0": C18 + ["--max-steps", "200000", "--seed", "5", "--portfolio", "u0"],
    "wls_forget": C18 + ["--max-steps", "200000", "--seed", "6", "--portfolio", "f0.01"],
    "sa_t3": C18 + ["--max-steps", "300000", "--seed", "7", "--algo", "sa"],
    "sa_t2": C13 + ["--max-steps", "100000", "--seed", "8", "--algo", "sa"],
}

BUILD = WORK = None
RESULTS = []
FOUND = {}


class Failed(Exception):
    pass


class Skipped(Exception):
    pass


def need(condition, text):
    if not condition: raise Failed(text)


def program(variant): return str(BUILD / (VARIANTS[variant] + EXE))
def sha(data): return hashlib.sha256(data).hexdigest()


def run(arguments, cwd=None, **settings):
    r = subprocess.run(arguments, capture_output=True, stdin=subprocess.DEVNULL, timeout=TIMEOUT, cwd=cwd or WORK, **settings)
    return r.returncode, r.stdout.decode("utf-8", "replace"), r.stderr.decode("utf-8", "replace")


def search(variant, options, folder, extra=()):
    target = options[options.index("--target") + 1]
    options = [x.replace("<DATA>", str(DATA)) for x in options]
    return [program(variant), "search", *options, "--lowest-target", target, "--threads", "1", "--race", "0", "--dir", str(folder), "--screen", "plain", *extra]


def events(folder): return [json.loads(line) for line in (Path(folder) / "log.jsonl").read_text(encoding="utf-8").splitlines() if line.strip()]
def result(folder): return [e for e in events(folder) if e["event"] == "result"][-1]


def files(folder, prefixes=("cover_", "near_")):
    return {p.name: sha(p.read_bytes()) for p in sorted(Path(folder).iterdir()) if p.name.startswith(prefixes) and p.suffix == ".txt"}


def snapshot(folder, without=()): return {p.name: p.read_bytes() for p in sorted(Path(folder).iterdir()) if p.is_file() and p.name not in without}


def summary(folder, code):
    r = result(folder)
    return {"exit": code, "traj": r["traj_hash_per_worker"], "steps": r["executed_steps_per_worker"], "smallest": r["smallest_cover"],
            "covers": files(folder, ("cover_",)), "near": files(folder, ("near_",))}


def test(group, name, variant, body):
    begin = time.monotonic()
    try:
        note = body(variant)
        RESULTS.append((group, name, variant, True, note or ""))
    except Failed as e: RESULTS.append((group, name, variant, False, str(e)))
    except Skipped as e: RESULTS.append((group, name, variant, None, str(e)))
    except Exception as e: RESULTS.append((group, name, variant, False, f"error in the test: {type(e).__name__}: {e}"))
    group_, name_, variant_, good, note = RESULTS[-1]
    print(f"{group:9} {name:24} {variant:10} {time.monotonic() - begin:6.1f} s  {'skipped' if good is None else 'passed' if good else 'FAILED'}{': ' if note else ''}{note}"[:400], flush=True)


# ---- same ------------------------------------------------------------------------------------

def same(variant):
    reference = json.loads(REFERENCE.read_text(encoding="utf-8"))["results"][variant]
    different, found = [], {}
    for name, options in FIXED.items():
        out = WORK / "same" / variant / name
        code, _, errors = run(search(variant, options, out))
        need(code in (0, 3) and not errors.strip(), f"{name}: exit code {code}, {errors.strip()[:200]}")
        found[name] = summary(out, code)
        if found[name] != reference[name]: different.append(name)
    FOUND[variant] = found
    need(not different, f"other results than the reference: {different}")
    return f"{len(FIXED)} runs equal to the reference"


# ---- selftest --------------------------------------------------------------------------------

def selftest(variant):
    out = WORK / "selftest" / variant
    out.mkdir(parents=True)
    code, output, errors = run([program(variant), "selftest", "--seed", "1", "--dir", str(out)])
    need(code == 0 and "selftest passed" in output + errors, f"exit code {code}, {(output + errors).strip()[-200:]}")


# ---- resume ----------------------------------------------------------------------------------

LONG = C18 + ["--max-steps", "2000000", "--seed", "11"]


def interrupt(arguments, how, after):
    """Starts the search, waits until it has worked for `after` seconds, then sends the signal. Returns exit code and error output."""
    settings = {"creationflags": subprocess.CREATE_NEW_PROCESS_GROUP} if WINDOWS else {}
    p = subprocess.Popen(arguments, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, cwd=WORK, **settings)
    time.sleep(after)
    if p.poll() is not None: raise Failed("the run ended before the signal")
    p.send_signal(signal.CTRL_BREAK_EVENT if WINDOWS else how)
    out, err = p.communicate(timeout=TIMEOUT)
    return p.returncode, err.decode("utf-8", "replace")


def resumed(variant, how):
    whole, cut = WORK / "resume" / variant / f"whole_{how}", WORK / "resume" / variant / f"cut_{how}"
    code, _, errors = run(search(variant, LONG, whole))
    need(code == 3, f"run without a break: exit code {code}, {errors.strip()[:200]}")
    code, errors = interrupt(search(variant, LONG, cut), how, 1.5)
    need(code == 3 and result(cut)["stop_reason"] == "signal", f"after the signal: exit code {code}, {result(cut).get('stop_reason')}, {errors.strip()[:200]}")
    stopped = result(cut)["executed_steps_per_worker"][0]
    need(0 < stopped < 2000000, f"stopped at step {stopped}")
    code, _, errors = run(search(variant, LONG, cut, ["--resume", "1"]))
    need(code == 3, f"resume: exit code {code}, {errors.strip()[:200]}")
    a, b = summary(whole, 3), summary(cut, 3)
    # At every stop a worker writes the best near-covering of its session (worker.hpp, run()). So the stop by the signal adds one near_ file.
    extra = {n: h for n, h in b["near"].items() if n not in a["near"]}
    need(all(b["near"].get(n) == h for n, h in a["near"].items()) and len(extra) <= 1, f"near files: {sorted(a['near'])} and {sorted(b['near'])}")
    a.pop("near"), b.pop("near")
    need(a == b, f"the resumed run differs: {[k for k in a if a[k] != b[k]]}")
    return f"stopped at step {stopped} of 2,000,000, then equal"


def resume_int(variant): return resumed(variant, signal.SIGINT if not WINDOWS else "break")
def resume_term(variant): return resumed(variant, signal.SIGTERM)


# ---- damaged ---------------------------------------------------------------------------------

def damaged(variant):
    base = WORK / "damaged" / variant / "base"
    code, errors = interrupt(search(variant, LONG, base), signal.SIGINT if not WINDOWS else "break", 1.0)
    need(code == 3 and (base / "worker_0.ckpt").is_file(), f"first session: exit code {code}, {errors.strip()[:200]}")
    good = (base / "worker_0.ckpt").read_bytes()
    cases = {"cut": good[:len(good) // 2], "empty": b"", "byte": good[:len(good) // 2] + bytes([good[len(good) // 2] ^ 0x40]) + good[len(good) // 2 + 1:],
             "end": good[:-1] + bytes([good[-1] ^ 1])}
    for name, data in cases.items():
        out = WORK / "damaged" / variant / name
        shutil.copytree(base, out)
        (out / "worker_0.ckpt").write_bytes(data)
        before = snapshot(out)
        code, output, errors = run(search(variant, LONG, out, ["--resume", "1"]))
        need(code == 1 and "worker_0.ckpt" in errors, f"{name}: exit code {code}, {errors.strip()[:200]}")
        logged(out, before, "worker_0.ckpt", name)
    seed = (DATA / "seed_57_13.txt").read_text(encoding="ascii").splitlines()
    for name, lines in {"point_out_of_range": ["1 2 3 4 5 6 7 8 9 10 11 12 99"] + seed[1:], "short_block": ["1 2 3"] + seed[1:], "letters": ["a b c"] + seed[1:]}.items():
        wrong = WORK / "damaged" / variant / f"{name}.txt"
        wrong.write_text("\n".join(lines) + "\n", encoding="ascii")
        out = WORK / "damaged" / variant / f"in_{name}"
        options = [x if x != "<DATA>/seed_57_13.txt" else str(wrong) for x in FIXED["wls_child"]]
        code, _, errors = run(search(variant, options, out))
        need(code == 1 and errors.strip(), f"input {name}: exit code {code}")
        need(not any(out.glob("cover_*")), f"input {name}: a covering was written")
    return f"{len(cases)} checkpoints and 3 input files refused"


def logged(out, before, word, name):
    """A refused start changes nothing but the log, which gets one error event that names the reason."""
    now = snapshot(out)
    need({k: v for k, v in now.items() if k != "log.jsonl"} == {k: v for k, v in before.items() if k != "log.jsonl"}, f"{name}: a file was changed")
    old, new = before["log.jsonl"], now["log.jsonl"]
    added = [json.loads(x) for x in new[len(old):].decode("utf-8").splitlines() if x.strip()]
    need(new.startswith(old) and len(added) == 1 and added[0]["event"] == "error" and word in added[0]["message"], f"{name}: the log got {added}")


# ---- lock ------------------------------------------------------------------------------------

def hold_lock(path):
    """Holds the lock of the program on run.lock, as another run would. Returns a function that releases it."""
    f = open(path, "a+b")
    if WINDOWS:
        import ctypes
        from ctypes import wintypes
        import msvcrt

        class OVERLAPPED(ctypes.Structure):
            _fields_ = [("Internal", ctypes.c_void_p), ("InternalHigh", ctypes.c_void_p), ("Offset", wintypes.DWORD), ("OffsetHigh", wintypes.DWORD), ("hEvent", wintypes.HANDLE)]
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.LockFileEx.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.DWORD, wintypes.DWORD, wintypes.DWORD, ctypes.POINTER(OVERLAPPED)]
        kernel.UnlockFileEx.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.DWORD, wintypes.DWORD, ctypes.POINTER(OVERLAPPED)]
        handle, place = msvcrt.get_osfhandle(f.fileno()), OVERLAPPED(OffsetHigh=0x40000000)      # the byte that the program locks
        need(kernel.LockFileEx(handle, 3, 0, 1, 0, ctypes.byref(place)), "the test cannot lock run.lock")
        def release(): kernel.UnlockFileEx(handle, 0, 1, 0, ctypes.byref(OVERLAPPED(OffsetHigh=0x40000000))); f.close()
    else:
        import fcntl
        fcntl.flock(f.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
        def release(): fcntl.flock(f.fileno(), fcntl.LOCK_UN); f.close()
    return release


def refused_here(variant, out, before, without=()):
    code, output, errors = run(search(variant, LONG, out, ["--resume", "1"]))
    need(code == 1 and "another run is using the folder" in errors, f"exit code {code}, {errors.strip()[:200]}")
    need(snapshot(out, without) == before, "a file was changed")


def lock(variant):
    out = WORK / "lock" / variant
    settings = {"creationflags": subprocess.CREATE_NEW_PROCESS_GROUP} if WINDOWS else {}
    p = subprocess.Popen(search(variant, LONG, out), stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, cwd=WORK, **settings)
    time.sleep(1.0)
    need(p.poll() is None, "the first run ended too early")
    busy = ("log.jsonl", "history.tsv") + tuple(x.name for x in out.glob("worker_*")) + tuple(x.name for x in out.glob("cover_*")) + tuple(x.name for x in out.glob("near_*"))
    code, output, errors = run(search(variant, LONG, out, ["--resume", "1"]))
    need(code == 1 and "another run is using the folder" in errors, f"second start: exit code {code}, {errors.strip()[:200]}")
    code, output, errors = run(search(variant, LONG, out))      # a new start: the old log alone already refuses it
    need(code == 1 and ("another run is using the folder" in errors or "belongs to another run" in errors), f"second new start: exit code {code}, {errors.strip()[:200]}")
    p.send_signal(signal.CTRL_BREAK_EVENT if WINDOWS else signal.SIGINT)
    p.communicate(timeout=TIMEOUT)
    need(p.returncode == 3, f"first run: exit code {p.returncode}")
    release = hold_lock(out / "run.lock")
    try:
        before = snapshot(out)
        refused_here(variant, out, before)
    finally: release()
    code, _, errors = run(search(variant, LONG, out, ["--resume", "1", "--seconds", "1"]))
    need(code == 3, f"after the release: exit code {code}, {errors.strip()[:200]}")
    return "a second run and a held lock refused; after the release the resume works"


# ---- verify ----------------------------------------------------------------------------------

def verifier(name, *arguments):
    r = subprocess.run([sys.executable, "-I", "-B", str(VERIFY / name), *map(str, arguments)], capture_output=True, stdin=subprocess.DEVNULL, timeout=TIMEOUT)
    return r.returncode, (r.stdout + r.stderr).decode("utf-8", "replace")


def verify(variant):
    out = WORK / "verify" / variant
    code, _, errors = run(search(variant, ["--v", "57", "--k", "13", "--t", "3", "--child", "<DATA>/seed_57_13.txt", "--target", "136", "--seconds", "120", "--seed", "1"], out))
    need(code == 0, f"C(57,13,3) to 136: exit code {code}, {errors.strip()[:200]}")
    t3 = out / "cover_57_13_3_136.txt"
    out2 = WORK / "verify" / variant / "t2"
    code, _, errors = run(search(variant, C13 + ["--max-steps", "40000", "--seed", "77"], out2))
    need(code == 0, f"C(13,4,2) to 13: exit code {code}")
    t2 = out2 / "cover_13_4_2_13.txt"
    for args in (("verify.py", 57, 13, 3, t3, "--blocks", 136), ("check_pairs.py", 57, 13, t3), ("verify.py", 13, 4, 2, t2, "--blocks", 13), ("check_t2.py", 13, 4, t2)):
        code, text = verifier(*args)
        need(code == 0, f"{args[0]} refused a covering: {text.strip()[-200:]}")
    for path, v, k, t in ((t3, 57, 13, 3), (t2, 13, 4, 2)):
        lines = [x for x in path.read_text(encoding="ascii").splitlines() if x.strip()]
        less = out / f"less_{t}.txt"
        less.write_text("\n".join(lines[1:]) + "\n", encoding="ascii")
        wrong = out / f"wrong_{t}.txt"
        wrong.write_text("\n".join([" ".join([str(v + 1)] + lines[0].split()[1:])] + lines[1:]) + "\n", encoding="ascii")
        second = ("check_pairs.py", v, k) if t == 3 else ("check_t2.py", v, k)
        for bad in (less, wrong):
            code, text = verifier("verify.py", v, k, t, bad)
            need(code == 1, f"verify.py accepted {bad.name}: exit code {code}")
            code, text = verifier(*second, bad)
            need(code != 0, f"{second[0]} accepted {bad.name}")
    return "4 coverings accepted, 4 wrong files refused by both"


# ---- readme ---------------------------------------------------------------------------------

def readme(variant):
    """The two examples of the README with their own commands: C(13,4,2) = 13, and C(57,13,3) to 136 with four workers."""
    if variant != "optimized": raise Skipped("the README uses the optimized program")
    one, two = WORK / "readme" / "c13", WORK / "readme" / "c57"
    code, _, errors = run([program(variant), "search", "--v", "13", "--k", "4", "--t", "2", "--target", "13", "--lowest-target", "13", "--init", "random", "--start", "16",
                           "--max-steps", "40000", "--seed", "77", "--threads", "1", "--dir", str(one)])
    need(code == 0 and (one / "cover_13_4_2_13.txt").is_file(), f"C(13,4,2): exit code {code}, {errors.strip()[:200]}")
    begin = time.monotonic()
    code, _, errors = run([program(variant), "search", "--v", "57", "--k", "13", "--t", "3", "--child", str(DATA / "seed_57_13.txt"), "--target", "136", "--lowest-target", "136",
                           "--seconds", "120", "--threads", "4", "--seed", "1", "--dir", str(two)])
    seconds = time.monotonic() - begin
    need(code == 0 and (two / "cover_57_13_3_136.txt").is_file(), f"C(57,13,3): exit code {code}, {errors.strip()[:200]}")
    for args in (("verify.py", 13, 4, 2, one / "cover_13_4_2_13.txt", "--blocks", 13), ("check_t2.py", 13, 4, one / "cover_13_4_2_13.txt"),
                 ("verify.py", 57, 13, 3, two / "cover_57_13_3_136.txt", "--blocks", 136), ("check_pairs.py", 57, 13, two / "cover_57_13_3_136.txt")):
        code, text = verifier(*args)
        need(code == 0, f"{args[0]} refused {Path(args[-1] if args[0] != 'verify.py' else args[4]).name}: {text.strip()[-200:]}")
    return f"both examples, verified; 136 blocks after {seconds:.2f} s with four workers (not a measurement)"


# ---- names -----------------------------------------------------------------------------------

def names(variant):
    out = WORK / "names" / variant / "ünïcödé_名前"
    code, _, errors = run(search(variant, C13 + ["--max-steps", "40000", "--seed", "77"], out))
    need(code == 0 and (out / "cover_13_4_2_13.txt").is_file(), f"UTF-8 folder: exit code {code}, {errors.strip()[:200]}")
    need(events(out)[0]["options"]["dir"].endswith("ünïcödé_名前"), "the log names another folder")
    if WINDOWS: return "UTF-8 folder (on Windows the arguments are UTF-16, so no invalid bytes can be given)"
    bad = os.fsencode(str(WORK / "names" / variant)) + b"/bad\xff"
    r = subprocess.run([os.fsencode(program(variant)), b"search", *[x.encode() for x in C13], b"--lowest-target", b"13", b"--dir", bad], capture_output=True, stdin=subprocess.DEVNULL, timeout=TIMEOUT)
    need(r.returncode == 1 and b"not valid Unicode" in r.stderr, f"invalid UTF-8: exit code {r.returncode}, {r.stderr[:200]!r}")
    need(not os.path.exists(bad), "a folder with the invalid name was made")
    return "UTF-8 folder; an argument that is not UTF-8 refused"


# ---- screen (Linux) --------------------------------------------------------------------------

def screen(variant):
    import pty
    import select
    out = WORK / "screen" / variant
    arguments = [program(variant), "search", *C13, "--lowest-target", "13", "--seed", "77", "--threads", "1", "--dir", str(out)]
    pid, fd = pty.fork()
    if pid == 0:
        os.environ.update({"COLUMNS": "80", "LINES": "30", "TERM": "xterm-256color"})
        os.environ.pop("NO_COLOR", None)
        os.execv(arguments[0], arguments)
    text, end = b"", time.monotonic() + 60
    while time.monotonic() < end:
        ready, _, _ = select.select([fd], [], [], 1.0)
        if ready:
            try: chunk = os.read(fd, 65536)
            except OSError: break
            if not chunk: break
            text += chunk
    _, status = os.waitpid(pid, 0)
    code = os.waitstatus_to_exitcode(status)
    shown = text.decode("utf-8", "replace")
    need(code == 0, f"exit code {code}")
    need("TARGET REACHED" in shown and "verify.py" in shown and "\x1b[" in shown, "no live screen or no block of the reached target")
    need("{" not in shown.split("TARGET REACHED")[0][-2000:] or '"event"' not in shown, "the JSON line was printed on a terminal")
    return f"{len(text)} bytes of screen, block of the target shown"


# ---- review (corrections after the review of 1.0.0) -------------------------------------------
# One test for each corrected defect. Each one failed with the programs of commit d994870 of the public copy (fdf36e2 of the archive)
# and passes with the corrected ones.

def c13_done(folder, variant):
    """A finished C(13,4,2) run: checkpoint, log, history and its covering."""
    code, _, errors = run(search(variant, C13 + ["--max-steps", "40000", "--seed", "77"], folder))
    need(code == 0 and (folder / "cover_13_4_2_13.txt").is_file(), f"C(13,4,2): exit code {code}, {errors.strip()[:200]}")
    return folder / "cover_13_4_2_13.txt"


def appended_links(variant):
    """B1: a second name (hard link) of log.jsonl or history.tsv is never written to."""
    base = WORK / "review" / variant / "links"
    out = base / "history"
    cover = c13_done(out, variant)
    before = cover.read_bytes()
    (out / "history.tsv").unlink()
    os.link(cover, out / "history.tsv")
    code, output, errors = run(search(variant, C13 + ["--max-steps", "40000", "--seed", "77"], out, ["--resume", "1"]))
    need(cover.read_bytes() == before, "history.tsv is a second name of the covering, and the covering was changed")
    need(code == 0 and "history.tsv is not written" in output + errors and "hard links" in output + errors, f"history: exit code {code}, {(output + errors).strip()[-300:]}")
    out = base / "log"
    c13_done(out, variant)
    outside = base / "outside.txt"
    outside.write_bytes(b"not a log\n")
    (out / "log.jsonl").rename(base / "log_moved.jsonl")
    os.link(outside, out / "log.jsonl")
    code, output, errors = run(search(variant, C13 + ["--max-steps", "40000", "--seed", "77"], out, ["--resume", "1"]))
    need(outside.read_bytes() == b"not a log\n", "log.jsonl is a second name of another file, and that file was changed")
    need(code == 1 and "hard links" in errors, f"log: exit code {code}, {errors.strip()[-300:]}")
    return "history as a second name of the covering: not written; log as a second name: refused; nothing changed"


def configuration_size(variant):
    """S1: options that would make a checkpoint too large to be read again are refused at the start (Linux: Windows limits a command line
    to 32,767 characters, which is too short for this test)."""
    out = WORK / "review" / variant / "configuration"
    cover = c13_done(WORK / "review" / variant / "configuration_source", variant)
    out.mkdir(parents=True)
    shutil.copy(cover, out / "c.txt")
    arguments = [program(variant), "search", "--v", "13", "--k", "4", "--t", "2", "--target", "13", "--lowest-target", "13", "--init", "child",
                 "--threads", "1", "--dir", "run", "--screen", "plain"] + ["--child", "c.txt"] * 14000
    code, _, errors = run(arguments, cwd=out)
    need(code == 1 and "bytes in a checkpoint" in errors and not (out / "run").exists(), f"exit code {code}, {errors.strip()[:300]}")
    return "14,000 --child files refused before anything was written"


def cut_lines(variant):
    """S3: a line that a crash cut off stays a line of its own in log.jsonl and history.tsv; the next one is complete."""
    out = WORK / "review" / variant / "cut"
    c13_done(out, variant)
    with open(out / "log.jsonl", "ab") as f: f.write(b'{"event":"progr')
    with open(out / "history.tsv", "ab") as f: f.write(b"0.5\t0\t1")
    code, _, errors = run(search(variant, C13 + ["--max-steps", "40000", "--seed", "77"], out, ["--resume", "1"]))
    need(code == 0, f"resume: exit code {code}, {errors.strip()[:200]}")
    log = (out / "log.jsonl").read_text(encoding="utf-8").splitlines()
    cut = log.index('{"event":"progr') if '{"event":"progr' in log else -1
    need(cut > 0 and all(json.loads(x)["event"] for x in log[cut + 1:]) and json.loads(log[cut + 1])["event"] == "start", f"log: {[x[:40] for x in log]}")
    history = (out / "history.tsv").read_text(encoding="utf-8").splitlines()
    need("0.5\t0\t1" in history and history[history.index("0.5\t0\t1") + 1] == "# resumed", f"history: {history[-4:]}")
    return "the cut lines kept; the next event and row begin lines of their own"


def starting_files(variant):
    """S5: an empty starting file, and a starting file that the start mode would not use, are refused."""
    out = WORK / "review" / variant / "starts"
    cover = c13_done(out / "c13", variant)
    (out / "empty.txt").write_text("", encoding="ascii")
    cases = {"empty --child": ["--v", "13", "--k", "4", "--t", "2", "--child", str(out / "empty.txt"), "--start", "16", "--target", "13"],
             "--child with --init random": C13 + ["--child", str(cover)],
             "--parent with --init random": ["--v", "56", "--k", "13", "--t", "3", "--init", "random", "--start", "140", "--parent", str(DATA / "seed_57_13.txt"), "--target", "136"]}
    words = {"empty --child": "holds no block", "--child with --init random": "--child is not used with --init random",
             "--parent with --init random": "--parent is not used with --init random"}
    for n, (name, options) in enumerate(cases.items()):
        code, _, errors = run(search(variant, options + ["--max-steps", "1000", "--seed", "1"], out / f"run{n}"))
        need(code == 1 and words[name] in errors and not (out / f"run{n}").exists(), f"{name}: exit code {code}, {errors.strip()[:200]}")
    return f"{len(cases)} starts refused before anything was written"


def large_checkpoint(variant):
    """S6: a checkpoint larger than 1 GiB is refused before it is read. The test file is removed again."""
    out = WORK / "review" / variant / "large"
    c13_done(out, variant)
    p = out / "worker_0.ckpt"
    head = p.read_bytes()[:64]
    try:
        with open(p, "r+b") as f:
            f.write(head)
            f.truncate((1 << 30) + 1)
        code, _, errors = run(search(variant, C13 + ["--max-steps", "40000", "--seed", "77"], out, ["--resume", "1"]))
    finally:
        p.unlink()
    need(code == 1 and "It was not read" in errors, f"exit code {code}, {errors.strip()[:300]}")
    return "1 GiB + 1 byte: refused before reading"


def profile_numbers(variant):
    """S7: profile counts the solved pairs, and writes null where it has no value, never the internal 2^30."""
    code, output, errors = run([program(variant), "profile", "--pv", "57", "--k", "13", "--t", "3", "--parent", str(DATA / "seed_57_13.txt"), "--top", "0", "--lowest-target", "1"])
    need(code == 0, f"exit code {code}, {errors.strip()[:200]}")
    r = json.loads(output.strip().splitlines()[-1])
    need(r["solved"] == 0 and r["best_exact_misses"] is None and 1073741824 not in r.values(), f"--top 0: {r}")
    return "--top 0: solved 0, best_exact_misses null"


def verifier_outputs(variant):
    """B2 and S4: verify.py never writes over a file; check_pairs.py refuses impossible parameters and an empty file."""
    if variant != "optimized": raise Skipped("the verifiers do not depend on the variant")
    out = WORK / "review" / "verifiers"
    cover = c13_done(out / "c13", "optimized")
    copy, other = out / "copy.txt", out / "other.txt"
    shutil.copy(cover, copy)
    other.write_bytes(b"keep\n")
    for name, extra in (("--json onto the checked file", ["--json", copy]), ("--canonical onto another file", ["--canonical", other]),
                        ("--json and --canonical with one name", ["--json", out / "same.txt", "--canonical", out / "same.txt"])):
        code, text = verifier("verify.py", 13, 4, 2, copy, "--blocks", 13, *extra)
        need(code == 2 and copy.read_bytes() == cover.read_bytes() and other.read_bytes() == b"keep\n" and not (out / "same.txt").exists(), f"{name}: exit code {code}, {text.strip()[-200:]}")
    code, text = verifier("verify.py", 13, 4, 2, copy, "--json", out / "new.json", "--canonical", out / "new.txt")
    need(code == 0 and (out / "new.json").is_file() and (out / "new.txt").is_file(), f"new files: exit code {code}")
    (out / "empty.txt").write_text("", encoding="ascii")
    for arguments, want in (((1, 3, out / "empty.txt"), 2), ((5, 3, out / "empty.txt"), 1), ((5, "x", out / "empty.txt"), 2), ((57, 13, out / "missing.txt"), 2), ((57, 13), 2)):
        code, text = verifier("check_pairs.py", *arguments)
        need(code == want and "COVERING" not in text, f"check_pairs.py {arguments}: exit code {code}, {text.strip()[-200:]}")
    return "3 writes over a file refused, new files written; 5 wrong calls of check_pairs.py refused"


def generator_input(variant):
    """S8: the start generator refuses impossible values at once, where it would have looped for ever (171 copies, 85 points of PG(3,4))."""
    if variant != "optimized": raise Skipped("the generator does not depend on the variant")
    out = WORK / "review" / "generator"
    try:
        r = subprocess.run([sys.executable, "-I", "-B", str(REPO / "starts" / "make_starts.py"), "4", "171", "14", "free", "x", "1", "1", str(out)],
                           capture_output=True, stdin=subprocess.DEVNULL, timeout=60)
    except subprocess.TimeoutExpired:
        raise Failed("no answer after 60 seconds")
    need(r.returncode == 2 and b"V <=" in r.stderr and not out.exists(), f"exit code {r.returncode}, {r.stderr[-200:]!r}")
    return "V = 171 for q = 4 refused at once"


def report(*arguments):
    r = subprocess.run([sys.executable, "-I", "-B", str(REPO / "tools" / "report.py"), *map(str, arguments)], capture_output=True, stdin=subprocess.DEVNULL, timeout=TIMEOUT)
    return r.returncode, r.stdout.decode("utf-8", "replace"), r.stderr.decode("utf-8", "replace")


def only_once(variant):
    if variant != "optimized": raise Skipped("the report reads the files of either variant in the same way")
    return WORK / "review" / "reports"


def report_annealing(variant):
    """S9: both report formats of annealing runs, which have no weight rule."""
    out = only_once(variant)
    for name in ("sa_t3", "sa_t2"):
        code, _, errors = run(search(variant, FIXED[name], out / name))
        need(code in (0, 3), f"{name}: exit code {code}")
        for extra in ((), ("--html",)):
            code, text, errors = report(out / name, *extra)
            need(code == 0 and ("| sa |" in text or "<td>sa</td>" in text), f"report of {name} {extra}: exit code {code}, {errors.strip()[-200:]}")
    return "Markdown and HTML of two annealing runs"


def two_sessions(variant):
    """A weighted run of two sessions whose last result event is removed, as after a crash."""
    two = WORK / "review" / "reports" / "two_sessions"
    if not two.exists():
        code, _, _ = run(search(variant, C18 + ["--max-steps", "300000", "--seed", "11"], two))
        code2, _, _ = run(search(variant, C18 + ["--max-steps", "600000", "--seed", "11"], two, ["--resume", "1"]))
        need(code == 3 and code2 == 3, f"two sessions: exit codes {code}, {code2}")
        lines = (two / "log.jsonl").read_text(encoding="utf-8").splitlines()
        last = max(i for i, x in enumerate(lines) if json.loads(x)["event"] == "result")
        (two / "log.jsonl").write_text("\n".join(lines[:last] + lines[last + 1:]) + "\n", encoding="utf-8")
    return two


def report_sessions(variant):
    """S10: the second session has no result event; the report says so and does not show the first result as the end."""
    only_once(variant)
    code, text, errors = report(two_sessions(variant))
    need(code == 0 and "Session 2 of 2 has no result event" in text and "600,000 steps" in text and "session 1 of 2" in text, f"{errors.strip()[-200:]} {text[text.find('**Result'):][:500]}")
    return "unfinished second session shown as such, with its 600,000 steps"


def rows_folder(variant):
    """A log and a history with rows at equal times, and a resume at the same time. The history has the column name of before the review
    (swaps), which the report still reads."""
    rows = WORK / "review" / "reports" / "rows"
    if not rows.exists():
        rows.mkdir(parents=True)
        shutil.copy(two_sessions(variant) / "log.jsonl", rows / "log.jsonl")
        (rows / "history.tsv").write_text(HISTORY_HEAD.replace("steps", "swaps") + "1.0\t0\t42\t5\t5\t42\t1000\t0\n1.5\t0\t42\t4\t4\t42\t2000\t0\n1.5\t0\t42\t4\t4\t42\t2000\t0\n"
                                          "# resumed\n1.5\t0\t42\t4\t4\t42\t2000\t0\n2.5\t0\t42\t3\t3\t42\t3000\t0\n2.5\t0\t42\t3\t3\t42\t3000\t0\n", encoding="ascii")
    return rows


def report_rows(variant):
    """S11: rows of one worker at one time count once, and no rate is taken across a resume (rates 2000 and 1000 steps/s)."""
    only_once(variant)
    code, text, errors = report(rows_folder(variant))
    need(code == 0 and text.count("\n| 0 | c8 |") == 1 and "Mean over the samples: 1.50 k steps" in text, f"{errors.strip()[-200:]} {text[text.find('Steps per'):][:400]}")
    return "worker 0 listed once; mean rate 1.50 k steps/s"


def report_names(variant):
    """S12: two run folders with the same name are two runs."""
    out = only_once(variant)
    for parent in ("a", "b"):
        if not (out / parent / "same_name").exists(): shutil.copytree(rows_folder(variant), out / parent / "same_name")
    code, text, errors = report(out / "a" / "same_name", out / "b" / "same_name")
    need(code == 0 and "| c8 | 2 | 2 |" in text, f"{errors.strip()[-200:]} {[x for x in text.splitlines() if x.startswith('| c8')]}")
    return "2 workers in 2 runs"


def cover_files(variant):
    """S13: every cover event names its file, or null, and its distinct blocks; the report lists exactly the saved files."""
    many = only_once(variant) / "c57"
    code, _, errors = run([program(variant), "search", "--v", "57", "--k", "13", "--t", "3", "--child", str(DATA / "seed_57_13.txt"), "--target", "136", "--lowest-target", "136",
                           "--seconds", "120", "--threads", "4", "--seed", "1", "--dir", str(many), "--screen", "plain"])
    need(code == 0, f"C(57,13,3): exit code {code}, {errors.strip()[:200]}")
    covers = [e for e in events(many) if e["event"] == "cover"]
    named = sorted(e["file"] for e in covers if e.get("file"))
    need(all("file" in e and "blocks_distinct" in e for e in covers) and named == sorted(p.name for p in many.glob("cover_*.txt")), f"{len(covers)} cover events, files named {named}")
    code, text, errors = report(many)
    need(code == 0 and text.count(".txt` |") == len(named), f"report of the saved coverings: {errors.strip()[-200:]}")
    return f"{len(covers)} cover events, {len(named)} files, all named"


def steps_words(variant):
    """S14: history.tsv calls its counter steps; the report names steps and accepted moves apart."""
    out = only_once(variant)
    code, _, errors = run(search(variant, FIXED["sa_t2"], out / "words"))
    need(code in (0, 3), f"annealing run: exit code {code}")
    need((out / "words" / "history.tsv").read_text(encoding="ascii").startswith(HISTORY_HEAD), "history.tsv does not name the column steps")
    code, text, errors = report(out / "words")
    need(code == 0 and "accepted moves" in text and "steps (proposals of annealing)" in text, f"{errors.strip()[-200:]} {text[text.find('**Result'):][:400]}")
    return "column steps; steps and accepted moves apart (old files with the column swaps: report_rows)"


HISTORY_HEAD = "time\tworker\tsize\tuncovered\tfewest\tfewest_size\tsteps\trestarts\n"


def printed_commands(variant):
    """Section 5 of the review: on a terminal the program names the verifiers of the release files, with python3 on Linux, and the printed
    commands work. The program is copied into the layout of the unpacked release files."""
    import pty
    import select
    here = WORK / "review" / variant / "release"
    (here / "verification").mkdir(parents=True)
    shutil.copy(program(variant), here)
    for p in VERIFY.glob("*.py"): shutil.copy(p, here / "verification")
    arguments = [str(here / Path(program(variant)).name), "search", *C13, "--lowest-target", "13", "--max-steps", "40000", "--seed", "77", "--threads", "1",
                 "--dir", str(here / "run"), "--screen", "plain"]
    pid, fd = pty.fork()
    if pid == 0:
        os.chdir(here)
        os.execv(arguments[0], arguments)
    text = b""
    while True:
        ready, _, _ = select.select([fd], [], [], 30.0)
        if not ready: break
        try: chunk = os.read(fd, 65536)
        except OSError: break
        if not chunk: break
        text += chunk
    os.waitpid(pid, 0)
    shown = text.decode("utf-8", "replace").replace("\r", "")
    commands = [x.replace("check it", "", 1).strip() for x in shown.splitlines() if x.lstrip().startswith("python") or x.startswith("check it")]
    need(len(commands) == 2 and all(x.startswith("python3 -I -B \"" + str(here / "verification")) for x in commands), f"printed: {commands}")
    for c in commands:
        r = subprocess.run(["bash", "-c", c], capture_output=True, stdin=subprocess.DEVNULL, timeout=TIMEOUT)
        need(r.returncode == 0, f"{c}: exit code {r.returncode}")
    return "both printed commands name verification/ and python3, and pass"


# ---- commands, a resume with other options, a --dir that is a file -------------------------------------

def commands(variant):
    for words in (["help"], ["--help"], ["-h"]):
        code, output, errors = run([program(variant), *words])
        need(code == 0 and "search   --v V" in output and not errors.strip(), f"{words}: exit code {code}")
    code, output, errors = run([program(variant), "--version"])
    need(code == 0 and re.fullmatch(r"OpenCovering \d+\.\d+\.\d+\S*\r?\n", output) and not errors, f"--version: exit code {code}, {output!r}")
    code, output, errors = run([program(variant), "serch"])
    need(code == 1 and errors.startswith("error: unknown command serch") and errors.count("\n") == 1 and "search   --v V" in output, f"unknown command: exit code {code}, {errors!r}")
    return "help, --help, -h and --version with exit code 0; an unknown command in one line and the help, exit code 1"


def resume_other_start(variant):
    out = WORK / "options" / variant / "start"
    code, _, errors = run(search(variant, C18 + ["--max-steps", "2000"], out))
    need(code == 3, f"first session: exit code {code}, {errors.strip()[:200]}")
    without = [x for i, x in enumerate(C18) if x != "--start" and (i == 0 or C18[i - 1] != "--start")]
    code, _, errors = run(search(variant, without + ["--max-steps", "4000"], out, ["--resume", "1"]))
    need(code == 1 and "checkpoint field configuration: start is 42 in the checkpoint" in errors and "tabu" not in errors, f"exit code {code}, {errors.strip()[:300]}")
    return "the message names --start"


def dir_is_file(variant):
    here = WORK / "options" / variant
    here.mkdir(parents=True, exist_ok=True)
    (here / "a_file").write_bytes(b"x")
    for extra in ([], ["--resume", "1"]):
        code, _, errors = run(search(variant, C13 + ["--max-steps", "100"], here / "a_file", extra))
        need(code == 1 and "exists and is not a folder" in errors and "COVCKP06" not in errors and (here / "a_file").read_bytes() == b"x", f"{extra}: exit code {code}, {errors.strip()[:300]}")
    return "refused as a file, with and without --resume; the file is unchanged"


# ---- time limit while coverings follow each other ------------------------------------------------
# From many random blocks, every drop of a block can give a covering again, without a move in between. The clock is also read after each
# covering, so --seconds holds; a stop there leaves the next covering unreported, as a signal does (cover_at_stop), and a resume reports it.

def time_limit(variant):
    out = WORK / "time" / variant / "limit"
    begin = time.monotonic()
    code, _, errors = run(search(variant, ["--v", "127", "--k", "32", "--t", "3", "--init", "random", "--start", "1100", "--target", "1", "--seconds", "2"], out))
    wall = time.monotonic() - begin
    need(code == 3 and result(out)["stop_reason"] == "time" and not errors.strip(), f"exit code {code}, {result(out).get('stop_reason')}, {errors.strip()[:200]}")
    need(any(e["event"] == "cover_at_stop" for e in events(out)), "the stop did not come between two coverings")
    need(wall < 10, f"{wall:.1f} s for --seconds 2")
    return f"{wall:.1f} s for --seconds 2, stopped between two coverings"


def time_resume(variant):
    options = ["--v", "80", "--k", "20", "--t", "3", "--init", "random", "--start", "600", "--target", "1", "--max-steps", "3000", "--seed", "5"]
    base = WORK / "time" / variant
    whole = base / "whole"
    code, _, errors = run(search(variant, options, whole))
    need(code == 3 and not errors.strip(), f"run without a break: exit code {code}, {errors.strip()[:200]}")
    def covers(folder): return [(e["worker"], e["size"], e["steps"]) for e in events(folder) if e["event"] == "cover"]
    for n, cut_after in enumerate((1.0, 0.6, 1.4, 0.3)):      # the stop must come between two coverings; each try in a new folder
        cut = base / f"cut_{n}"
        code, _, errors = run(search(variant, options, cut, ["--seconds", str(cut_after)]))
        need(code == 3 and result(cut)["stop_reason"] == "time", f"first session: exit code {code}, {errors.strip()[:200]}")
        if any(e["event"] == "cover_at_stop" for e in events(cut)): break
    else: raise Failed("no stop between two coverings in four tries")
    code, _, errors = run(search(variant, options, cut, ["--resume", "1", "--seconds", "0.5"]))      # a second cut, anywhere
    need(code == 3, f"second session: exit code {code}, {errors.strip()[:200]}")
    code, _, errors = run(search(variant, options, cut, ["--resume", "1"]))
    need(code == 3, f"last session: exit code {code}, {errors.strip()[:200]}")
    a, b = summary(whole, 3), summary(cut, 3)
    a.pop("near"), b.pop("near")      # every stop writes the best near-covering of its session
    need(a == b, f"the resumed run differs: {[k for k in a if a[k] != b[k]]}")
    need(covers(whole) == covers(cut), f"other cover events: {len(covers(whole))} and {len(covers(cut))}")
    return f"stopped by time after {cut_after} s between two coverings, resumed twice: the same moves, {len(covers(whole))} cover events and files"


GROUPS = {"same": [("fixed_runs", same)], "selftest": [("selftest", selftest)],
          "resume": [("signal_int", resume_int)] + ([] if WINDOWS else [("signal_term", resume_term)]),
          "damaged": [("checkpoints_and_inputs", damaged)], "lock": [("second_run_and_held_lock", lock)], "verify": [("both_verifiers", verify)], "readme": [("examples", readme)],
          "commands": [("help_and_version", commands), ("resume_other_start", resume_other_start), ("dir_is_file", dir_is_file)],
          "time": [("limit_between_coverings", time_limit), ("resume_after_time", time_resume)],
          "names": [("utf8", names)], "screen": [] if WINDOWS else [("pseudo_terminal", screen)],
          "review": [("appended_links", appended_links)] + ([] if WINDOWS else [("configuration_size", configuration_size)]) +
                    [("cut_lines", cut_lines), ("starting_files", starting_files), ("large_checkpoint", large_checkpoint), ("profile_numbers", profile_numbers),
                     ("verifier_outputs", verifier_outputs), ("generator_input", generator_input),
                     ("report_annealing", report_annealing), ("report_sessions", report_sessions), ("report_rows", report_rows), ("report_names", report_names),
                     ("cover_files", cover_files), ("steps_words", steps_words)] +
                    ([] if WINDOWS else [("printed_commands", printed_commands)])}


def processor():
    if WINDOWS:
        r = subprocess.run(["powershell", "-NoProfile", "-Command", "(Get-CimInstance Win32_Processor).Name"], capture_output=True, stdin=subprocess.DEVNULL, timeout=60)
        return r.stdout.decode("utf-8", "replace").strip() or os.environ.get("PROCESSOR_IDENTIFIER", "unknown")
    try: return next((l.split(":", 1)[1].strip() for l in Path("/proc/cpuinfo").read_text().splitlines() if l.startswith("model name")), "unknown")
    except OSError: return "unknown"


def main():
    global BUILD, WORK
    a = sys.argv[1:]
    if len(a) != 5 or a[0] != "--build" or a[2] != "--work" or a[4] != "--go":
        print(__doc__ + "\nNothing was done.")
        return 2
    BUILD, WORK = Path(a[1]).resolve(), Path(a[3]).resolve()
    if WORK.exists(): print("<WORK> exists. Nothing was done."); return 2
    if REPO in WORK.parents: print("<WORK> must be outside the repository. Nothing was done."); return 2
    missing = [program(v) for v in VARIANTS if not Path(program(v)).is_file()]
    if missing: print(f"not found: {missing}. Nothing was done."); return 2
    WORK.mkdir(parents=True)
    print(f"portable tests, {'Windows' if WINDOWS else 'Linux'}, programs in {BUILD}")
    print(f"system: {platform.platform()}; processor: {processor()}; {os.cpu_count()} logical processors; Python {platform.python_version()}")
    for group, tests in GROUPS.items():
        for name, body in tests:
            for variant in VARIANTS: test(group, name, variant, body)
    (WORK / "fixed_runs_found.json").write_text(json.dumps({"system": platform.platform(), "processor": processor(), "results": FOUND}, indent=1) + "\n", encoding="utf-8")
    failed = sum(good is False for _, _, _, good, _ in RESULTS)
    skipped = sum(good is None for _, _, _, good, _ in RESULTS)
    print(f"{failed} failed, {len(RESULTS) - failed - skipped} passed, {skipped} skipped")
    return 1 if failed else 0


if __name__ == "__main__": sys.exit(main())
