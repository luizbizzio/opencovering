# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Luiz Bizzio
# Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
"""A Markdown or HTML report of one or more OpenCovering run folders. Standard library only. It only reads the run folders.

  python -I -B tools/report.py RUN_FOLDER [RUN_FOLDER ...] [--out REPORT.md]
  python -I -B tools/report.py RUN_FOLDER [RUN_FOLDER ...] --html --out REPORT.html

Without --out the report is printed. --out must name a new file outside the run folders.
--html writes one self-contained HTML file: inline CSS and SVG charts, light and dark, no script, no network, no other file. Its charts:
the fewest uncovered sets over time, one line per worker; the saved coverings by time; steps per second. Every text from the files is
escaped.

It reads log.jsonl (settings, coverings, results of every session) and, if it is there, history.tsv (the numbers of every worker over
time). It writes the settings, the result, the saved coverings, simple text charts, steps per second, restarts, the time without progress
and a table by weight rule. It says how many runs and seeds it has. A table of rules describes these runs only: it never calls a rule
better, because a few runs of a random search do not show that.

A step is one move of the weighted search (a swap of one point of one block), or one proposal of annealing, most of which are refused;
the accepted moves are counted apart. A session is the part of a run from one start to the next; a session without a result event did not
end normally, or is still running, and is shown as such. Logs and history files of all 1.0.0 versions are read (review of 1.0.0, S9 to
S14).
"""
import argparse
import json
import sys
from pathlib import Path

BARS = 40      # width of a text chart


def read_log(folder):
    """The events of log.jsonl, in order. A line that is not JSON (a cut line) is counted, not used."""
    events, bad = [], 0
    with open(folder / "log.jsonl", encoding="utf-8", errors="replace") as f:
        for line in f:
            try:
                e = json.loads(line)
            except ValueError:
                bad += 1
                continue
            if isinstance(e, dict):
                events.append(e)
            else:
                bad += 1
    return events, bad


def read_history(folder):
    """Rows of history.tsv as dictionaries of numbers; '-' becomes None. Lines that begin with # are notes; '# resumed' begins the next
    session, and each row gets its session (0, 1, ...). Files written before the review of 1.0.0 call the column `steps` `swaps`: both are
    read as `steps`. A worker with several rows at the same time of the same session keeps the last one, never their sum (S11)."""
    p = folder / "history.tsv"
    if not p.is_file():
        return None
    rows, head, session = {}, None, 0
    with open(p, encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.rstrip("\r\n")
            if line.startswith("# resumed"):
                session += 1
                continue
            if not line or line.startswith("#"):
                continue
            cells = line.split("\t")
            if head is None:
                head = ["steps" if k == "swaps" else k for k in cells]
                continue
            if len(cells) != len(head):
                continue
            try:
                row = {k: None if v == "-" else (float(v) if k == "time" else int(v)) for k, v in zip(head, cells)}
            except ValueError:      # a row cut off by a crash
                continue
            if row.get("time") is None or row.get("worker") is None or row.get("steps") is None:
                continue
            row["session"] = session
            rows[(session, row["time"], row["worker"])] = row      # the last observation wins
    return sorted(rows.values(), key=lambda r: (r["session"], r["time"], r["worker"]))


def rule_names(first, opts):
    """The words of --portfolio for each worker. Annealing has no weight rule; its start event says null (S9)."""
    algo = opts.get("algo", "wls")
    rules = first.get("weight_rule_per_worker")
    if algo == "sa" or not isinstance(rules, list):
        return ["sa" if algo == "sa" else "-"] * int(opts.get("threads") or 0)
    out = []
    for rule in rules:
        if not isinstance(rule, dict):
            out.append("-")
        elif not rule.get("weights", True):
            out.append("nw")
        elif rule.get("forget") is not None:
            out.append(("f" if rule.get("local_min") else "g") + f"{rule['forget']:g}")
        elif rule.get("cap", 0) >= 1 << 20:
            out.append("u1" if rule.get("local_min") else "u0")
        else:
            out.append(f"c{rule.get('cap')}")
    return out


def seconds(x):
    if x is None:
        return "-"
    if x < 10:
        return f"{x:.2f} s"
    if x < 60:
        return f"{x:.1f} s"
    s = int(x)
    return f"{s // 3600}:{s // 60 % 60:02d}:{s % 60:02d}"


def rate(x):
    for limit, unit in ((1e9, "G"), (1e6, "M"), (1e3, "k")):
        if x >= limit:
            return f"{x / limit:.2f} {unit}"
    return f"{x:.0f}"


def number(x):
    return f"{x:,}" if isinstance(x, int) else "-"


def chart(points, label):
    """A horizontal bar per point: (time, value) or (time, value, note). The longest bar is the largest value."""
    points = [(p[0], p[1], p[2] if len(p) > 2 else "") for p in points if p[1] is not None]
    if not points:
        return ["(no data)"]
    top = max(v for _, v, _ in points) or 1
    out = [f"{label}, one line per sample (largest = {top}):", "", "```text"]
    for t, v, note in points:
        out.append(f"{seconds(t):>9}  {'#' * max(1 if v else 0, round(v / top * BARS)):<{BARS}}  {v}{note}")
    out.append("```")
    return out


def thin(points, most=30):
    """At most `most` points, evenly chosen, always with the last one."""
    if len(points) <= most:
        return points
    step = len(points) / most
    picked = [points[int(i * step)] for i in range(most)]
    if picked[-1] is not points[-1]:
        picked[-1] = points[-1]
    return picked


def analyse(folder):
    """Everything both formats show, from one run folder."""
    events, bad = read_log(folder)
    sessions = []      # in the order of the file: each start with the events after it, up to the next start (S10)
    for e in events:
        if e.get("event") == "start":
            sessions.append({"start": e, "events": [], "result": None})
        elif sessions:
            sessions[-1]["events"].append(e)
            if e.get("event") == "result":
                sessions[-1]["result"] = e
    if not sessions:
        raise SystemExit(f"{folder}: log.jsonl has no start event")
    first = sessions[0]["start"]
    opts = first.get("options") or {}
    algo = opts.get("algo", "wls")
    a = {"folder": folder, "bad": bad, "sessions": sessions, "first": first, "opts": opts, "algo": algo, "rules": rule_names(first, opts),
         "seed": opts.get("seed"), "history": read_history(folder)}
    # time of the run: each session counts after the ones before it; one without a result counts up to its latest event
    offsets, total = [], 0.0
    for s in sessions:
        offsets.append(total)
        walls = [e["wall"] for e in s["events"] if isinstance(e.get("wall"), (int, float))]
        s["wall"] = s["result"]["wall"] if s["result"] and isinstance(s["result"].get("wall"), (int, float)) else max(walls, default=0.0)
        total += s["wall"]
    a["total"] = total
    # coverings: since the review of 1.0.0 every cover event names its file, or null, and its number of distinct blocks (S13)
    covers = []
    for i, s in enumerate(sessions):
        for e in s["events"]:
            if e.get("event") == "cover":
                covers.append({"time": offsets[i] + (e.get("wall") or 0), "blocks": e.get("blocks_distinct", e.get("size")), "worker": e.get("worker"),
                               "file": e.get("file"), "named": "file" in e})
    a["covers"] = covers
    if any(c["named"] for c in covers):
        a["saved"] = [c for c in covers if c["file"]]
        a["saved_note"] = "Saved coverings (from the cover events: the file and its number of distinct blocks)"
    else:
        a["saved"], seen = [], set()
        for c in sorted(covers, key=lambda c: c["time"]):
            if c["blocks"] not in seen:
                seen.add(c["blocks"])
                a["saved"].append(c)
        a["saved_note"] = ("Time of each smaller covering (the first worker that reported it; this log is older than the review of 1.0.0 "
                           "and names no files, and its sizes may count a repeated block twice)")
    a["completed"] = [(i, s["result"]) for i, s in enumerate(sessions) if s["result"]]
    a["finished"] = sessions[-1]["result"] is not None
    latest = {}      # the newest numbers of each worker in the last session
    for e in sessions[-1]["events"]:
        if e.get("event") in ("cover", "stop", "progress") and isinstance(e.get("worker"), int):
            latest[e["worker"]] = e
    a["latest"] = latest
    a["progress"] = progress(a)
    return a


def history_groups(history):
    """(session, time) -> {worker: row}, in time order."""
    groups = {}
    for r in history:
        groups.setdefault((r["session"], r["time"]), {})[r["worker"]] = r
    return [(key, groups[key]) for key in sorted(groups)]


def step_rates(history):
    """Steps per second of all workers between two samples of the same session: never across a resume, never at equal times (S11)."""
    out, groups = [], history_groups(history)
    for (k0, g0), (k1, g1) in zip(groups, groups[1:]):
        if k0[0] != k1[0] or k1[1] <= k0[1]:
            continue
        common = set(g0) & set(g1)
        d = sum(g1[w]["steps"] - g0[w]["steps"] for w in common)
        if common and d >= 0:
            out.append((k1[1], d / (k1[1] - k0[1])))
    return out


def progress(a):
    """Times of progress: a smaller covering, or fewer uncovered sets at the smallest size, seen at the times of history.tsv."""
    history = a["history"]
    if not history:
        return None
    marks, best = [], None
    for (_, t), g in history_groups(history):
        known = [(r["fewest_size"], r["fewest"]) for r in g.values() if r.get("fewest") is not None and r.get("fewest_size") is not None]
        if known and (best is None or min(known) < best):
            best = min(known)
            marks.append(t)
    smallest = None
    for c in sorted(a["covers"], key=lambda c: c["time"]):
        if c["blocks"] is not None and (smallest is None or c["blocks"] < smallest):
            smallest = c["blocks"]
            marks.append(c["time"])
    marks = sorted(set(marks))
    end = max(r["time"] for r in history)
    final = {}
    for r in history:
        final[r["worker"]] = r      # sorted by session and time: the last row of each worker
    return {"marks": marks, "gaps": [(b - x, x) for x, b in zip(marks, marks[1:])], "end": end, "final": final}


def result_lines(a):
    """The result as (bold label, text) pairs, the same for both formats."""
    out, sessions = [], a["sessions"]
    unit = "proposals of annealing" if a["algo"] == "sa" else "moves"
    if a["completed"]:
        i, r = a["completed"][-1]
        what = "Result" if a["finished"] else f"Last completed result (session {i + 1} of {len(sessions)})"
        out.append((what, f"smallest covering {r.get('smallest_cover') or 'none'} blocks; target {r.get('target')}; stop reason `{r.get('stop_reason')}`; "
                          f"{number(r.get('steps'))} steps ({unit}) and {number(r.get('accepted'))} accepted moves in all workers by then."))
    if not a["finished"]:
        latest = a["latest"]
        steps = [latest[w].get("steps") for w in sorted(latest)]
        out.append((f"Session {len(sessions)} of {len(sessions)} has no result event",
                    "it did not end normally, or is still running. " + (f"The newest worker events say {number(sum(x for x in steps if isinstance(x, int)))} steps "
                    f"in all workers (per worker: {steps}), smallest covering per worker {[latest[w].get('smallest_cover') or None for w in sorted(latest)]}."
                    if latest else "It has no worker event.")))
    out.append(("Time", f"{seconds(a['total'])} in {len(sessions)} session(s), {len(a['completed'])} of them with a result."))
    if a["completed"]:
        out.append(("Fewest uncovered sets per worker", f"{a['completed'][-1][1].get('best_uncovered_per_worker')} at the last result."))
    return out


def run_report(folder):
    a = analyse(folder)
    first, opts, rules, history = a["first"], a["opts"], a["rules"], a["history"]
    out = [f"## Run `{folder.name}`", "", f"Folder: `{folder}`", ""]
    cell = f"C({opts.get('v')},{opts.get('k')},{opts.get('t')})"
    out += ["**Settings** (from the first start event):", "", "| Setting | Value |", "|---|---|"]
    for name, value in settings(a, cell):
        out.append(f"| {name} | {value} |")
    out.append("")
    out += ["**Result:**", ""] + [f"- **{k}:** {v}" for k, v in result_lines(a)]
    out += ["- **A covering file is checked only by the separate verifiers** (`verification/` in the release files, `tests/verification` in the repository), not by this report.", ""]
    if a["saved"]:
        out += [f"**{a['saved_note']}:**", "", "| Blocks | Worker | Time of the run | File |", "|---:|---:|---:|---|"]
        for c in a["saved"]:
            out.append(f"| {c['blocks']} | {c['worker']} | {seconds(c['time'])} | {'`' + c['file'] + '`' if c['file'] else '-'} |")
        out.append("")
    else:
        out += ["**Coverings:** none written in this run.", ""]
    if history is None:
        out += ["*No history.tsv in this folder (versions before 1.0.0 do not write it): no charts.*", ""]
        return out, a, None
    if not history:
        out += ["*history.tsv has no row: no charts.*", ""]
        return out, a, None
    fewest = []
    for (_, t), g in history_groups(history):
        known = [(r["fewest_size"], r["fewest"]) for r in g.values() if r.get("fewest") is not None and r.get("fewest_size") is not None]
        fewest.append((t, min(known)[1], f" @{min(known)[0]}") if known else (t, None))
    smallest_size = min((r["fewest_size"] for r in history if r.get("fewest_size") is not None), default=None)
    out += chart(thin(fewest), f"Fewest uncovered sets of all workers, at the smallest size of the session (written @size; {smallest_size} blocks at the end)")
    out.append("")
    rates = step_rates(history)
    if rates:
        out += chart(thin([(t, round(v)) for t, v in rates]), "Steps per second, all workers (between samples of one session)")
        out += ["", f"Mean over the samples: {rate(sum(v for _, v in rates) / len(rates))} steps per second.", ""]
    p = a["progress"]
    out += ["**Time without progress** (progress: a smaller covering, or fewer uncovered sets at the smallest size; seen at the times of history.tsv):", ""]
    if p["marks"]:
        if p["gaps"]:
            g, at = max(p["gaps"])
            out.append(f"- Longest time between two improvements: {seconds(g)}, from {seconds(at)}.")
        out.append(f"- From the last improvement, at {seconds(p['marks'][-1])}, to the last row, at {seconds(p['end'])}: {seconds(max(0.0, p['end'] - p['marks'][-1]))}.")
    else:
        out.append("- No improvement was seen.")
    out.append("")
    out += ["**Workers at their last row:**", "", "| Worker | Rule | Size | Fewest | Restarts | Steps |", "|---:|---|---:|---|---:|---:|"]
    for w, r in sorted(p["final"].items()):
        few = "-" if r.get("fewest") is None else f"{r['fewest']} @{r['fewest_size']}"
        out.append(f"| {w} | {rules[w] if w < len(rules) else '-'} | {r.get('size')} | {few} | {r.get('restarts')} | {r['steps']:,} |")
    out.append("")
    return out, a, (p["final"], p["end"])


def settings(a, cell):
    first, opts, rules = a["first"], a["opts"], a["rules"]
    rows = [("cell", cell), ("target", opts.get("target")), ("lowest target", opts.get("lowest_target")),
            ("start", str(opts.get("init")) + (f", {opts.get('start')} blocks" if opts.get("start") else "")),
            ("workers", opts.get("threads")), ("seed", opts.get("seed")), ("algorithm", a["algo"]), ("weight rules", ", ".join(sorted(set(rules))) or "-"),
            ("time limit", seconds(opts.get("seconds")) if opts.get("seconds") else "none"), ("step limit", opts.get("max_steps") or "none"),
            ("program", f"{first.get('program')} {first.get('version')} ({first.get('build_variant')})"), ("commit", f"`{first.get('commit')}` ({first.get('commit_state')})"),
            ("source hash", f"`{first.get('source_tree_hash')}`"), ("program file SHA-256", f"`{first.get('executable_sha256')}`"), ("sessions", len(a["sessions"]))]
    if a["bad"]:
        rows.append(("lines of log.jsonl that are not JSON", a["bad"]))
    return rows


def add_rules(by_rule, a, final):
    """Totals by weight rule. A run is counted by its full folder path, so two folders with the same name are two runs (S12)."""
    if not final:
        return
    per_worker, end = final
    for w, r in per_worker.items():
        name = a["rules"][w] if w < len(a["rules"]) else "-"
        x = by_rule.setdefault(name, {"workers": 0, "runs": set(), "steps": 0, "seconds": 0.0, "restarts": 0, "fewest": []})
        x["workers"] += 1; x["runs"].add(str(a["folder"])); x["steps"] += r["steps"]; x["seconds"] += end; x["restarts"] += r.get("restarts") or 0
        if r.get("fewest") is not None:
            x["fewest"].append((r["fewest_size"], r["fewest"]))


def rule_rows(by_rule):
    rows = []
    for name in sorted(by_rule):
        x = by_rule[name]
        few = ", ".join(f"{u} @{s}" for s, u in sorted(x["fewest"])[:3]) + (" ..." if len(x["fewest"]) > 3 else "")
        rows.append((name, x["workers"], len(x["runs"]), few or "-", rate(x["steps"] / x["seconds"]) if x["seconds"] else "-", f"{x['restarts'] / x['workers']:.1f}"))
    return rows


RULE_HEAD = ("Rule", "Workers", "Runs", "Fewest at the end (fewest @size)", "Mean steps/s per worker", "Restarts per worker")


# ---- HTML (--html) ---------------------------------------------------------------------------
# One file without network and without other files: inline CSS and SVG, no script. Every text from the files is escaped.

PALETTE = ["#2f6fdf", "#d9622b", "#2a9d6f", "#b8418f", "#8a6d1f", "#4b8fa8", "#c23b3b", "#6a5acd"]
CSS = """
:root { --bg: #ffffff; --fg: #1d2330; --dim: #5d6573; --line: #d7dbe2; --panel: #f5f7fa; --warn: #fff4d6; --warnline: #e0b84a; }
@media (prefers-color-scheme: dark) {
  :root { --bg: #14171c; --fg: #e4e7ec; --dim: #9aa3b2; --line: #343a45; --panel: #1c2027; --warn: #2e2716; --warnline: #8a7330; }
}
body { background: var(--bg); color: var(--fg); font: 15px/1.5 system-ui, -apple-system, "Segoe UI", sans-serif; max-width: 1040px; margin: 2em auto; padding: 0 1em; }
h1 { font-size: 1.6em; } h2 { font-size: 1.25em; margin-top: 2em; border-bottom: 1px solid var(--line); padding-bottom: .2em; }
h3 { font-size: 1.05em; margin-top: 1.4em; }
table { border-collapse: collapse; margin: .6em 0 1em; font-variant-numeric: tabular-nums; }
th, td { border: 1px solid var(--line); padding: .25em .6em; text-align: left; vertical-align: top; }
th { background: var(--panel); } td.n { text-align: right; }
code { font-family: ui-monospace, Consolas, monospace; font-size: .9em; word-break: break-all; }
.note { background: var(--warn); border-left: 4px solid var(--warnline); padding: .5em .8em; margin: .8em 0; }
.dim { color: var(--dim); }
svg { display: block; max-width: 100%; height: auto; margin: .4em 0 1.2em; }
svg text { fill: var(--dim); font: 11px system-ui, sans-serif; }
svg .axis { stroke: var(--line); } svg .grid { stroke: var(--line); stroke-dasharray: 2 3; }
.legend span { display: inline-block; margin-right: 1.2em; } .legend i { display: inline-block; width: 1.4em; height: .25em; vertical-align: middle; margin-right: .3em; }
"""


def esc(x):
    import html
    return html.escape("" if x is None else str(x), quote=True)


def svg_chart(series, title, y_label, step=False, points=False, integer=True):
    """series: list of (name, colour, [(x, y), ...]). x is the time of the run in seconds. A line per series, or steps."""
    series = [(n, c, sorted(p)) for n, c, p in series if p]
    if not series:
        return f"<p class='dim'>{esc(title)}: no data.</p>"
    w, h, left, right, top, bottom = 900, 300, 64, 16, 14, 40
    xs = [x for _, _, p in series for x, _ in p]
    ys = [y for _, _, p in series for _, y in p]
    x0, x1 = 0.0, max(xs) or 1.0
    y0, y1 = min(0, min(ys)), max(ys) or 1
    if y1 == y0:
        y1 = y0 + 1
    sx = lambda x: left + (x - x0) / (x1 - x0) * (w - left - right)
    sy = lambda y: top + (1 - (y - y0) / (y1 - y0)) * (h - top - bottom)
    out = [f"<svg viewBox='0 0 {w} {h}' role='img' aria-label='{esc(title)}'><title>{esc(title)}</title>"]
    for i in range(5):
        yv = y0 + (y1 - y0) * i / 4
        out.append(f"<line class='grid' x1='{left}' x2='{w - right}' y1='{sy(yv):.1f}' y2='{sy(yv):.1f}'/>")
        label = f"{yv:,.0f}" if integer or abs(yv) >= 100 else f"{yv:.2f}"
        out.append(f"<text x='{left - 6}' y='{sy(yv) + 4:.1f}' text-anchor='end'>{esc(label)}</text>")
    for i in range(6):
        xv = x0 + (x1 - x0) * i / 5
        out.append(f"<line class='axis' x1='{sx(xv):.1f}' x2='{sx(xv):.1f}' y1='{h - bottom}' y2='{h - bottom + 4}'/>")
        out.append(f"<text x='{sx(xv):.1f}' y='{h - bottom + 17}' text-anchor='middle'>{esc(seconds(xv))}</text>")
    out.append(f"<line class='axis' x1='{left}' x2='{w - right}' y1='{h - bottom}' y2='{h - bottom}'/>")
    out.append(f"<text x='{(left + w - right) / 2:.0f}' y='{h - 6}' text-anchor='middle'>time of the run</text>")
    out.append(f"<text x='12' y='{(top + h - bottom) / 2:.0f}' text-anchor='middle' transform='rotate(-90 12 {(top + h - bottom) / 2:.0f})'>{esc(y_label)}</text>")
    for name, colour, p in series:
        coords = []
        for i, (x, y) in enumerate(p):
            if step and i:
                coords.append(f"{sx(x):.1f},{sy(p[i - 1][1]):.1f}")
            coords.append(f"{sx(x):.1f},{sy(y):.1f}")
        out.append(f"<polyline fill='none' stroke='{colour}' stroke-width='1.8' points='{' '.join(coords)}'><title>{esc(name)}</title></polyline>")
        if points:
            out += [f"<circle cx='{sx(x):.1f}' cy='{sy(y):.1f}' r='3' fill='{colour}'><title>{esc(f'{y} at {seconds(x)}')}</title></circle>" for x, y in p]
    out.append("</svg>")
    legend = "".join(f"<span><i style='background:{c}'></i>{esc(n)}</span>" for n, c, _ in series)
    return f"<h3>{esc(title)}</h3>" + "".join(out) + (f"<div class='legend dim'>{legend}</div>" if len(series) > 1 else "")


def html_table(head, rows, numeric=()):
    out = ["<table><tr>" + "".join(f"<th>{esc(h)}</th>" for h in head) + "</tr>"]
    for r in rows:
        out.append("<tr>" + "".join(f"<td{' class=n' if i in numeric else ''}>{esc(v)}</td>" for i, v in enumerate(r)) + "</tr>")
    return "".join(out) + "</table>"


def html_text(text):
    """A text of result_lines() in HTML: `code` becomes <code>, everything else is escaped."""
    parts = text.split("`")
    return "".join(f"<code>{esc(p)}</code>" if i % 2 else esc(p) for i, p in enumerate(parts))


def html_run(folder):
    """The same content as run_report(), as HTML with SVG charts. Returns (html, analysis, final)."""
    a = analyse(folder)
    opts, rules, history = a["opts"], a["rules"], a["history"]
    cell = f"C({opts.get('v')},{opts.get('k')},{opts.get('t')})"
    out = [f"<h2>Run <code>{esc(folder.name)}</code></h2>", f"<p class='dim'>Folder: <code>{esc(folder)}</code></p>", "<h3>Settings (from the first start event)</h3>"]
    out.append(html_table(("Setting", "Value"), [(k, str(v).strip("`")) for k, v in settings(a, cell)]))
    out.append("<h3>Result</h3><ul>" + "".join(f"<li><b>{esc(k)}:</b> {html_text(v)}</li>" for k, v in result_lines(a)) + "</ul>")
    out.append("<p class='note'>A covering file is checked only by the separate verifiers (<code>verification/</code> in the release files, "
               "<code>tests/verification</code> in the repository), not by this report.</p>")
    if a["saved"]:
        firsts, smallest = [], None
        for c in sorted(a["saved"], key=lambda c: c["time"]):
            if c["blocks"] is not None and (smallest is None or c["blocks"] < smallest):
                smallest = c["blocks"]
                firsts.append((c["time"], c["blocks"]))
        out.append(svg_chart([("smallest saved covering", PALETTE[0], firsts)], "Saved coverings by time (the smallest so far)", "blocks", step=True, points=True))
        out.append(f"<p>{esc(a['saved_note'])}:</p>")
        out.append(html_table(("Blocks", "Worker", "Time of the run", "File"), [(c["blocks"], c["worker"], seconds(c["time"]), c["file"] or "-") for c in a["saved"]], numeric=(0, 1, 2)))
    else:
        out.append("<p>Coverings: none written in this run.</p>")
    if not history:
        out.append("<p class='note'>No history.tsv rows in this folder (versions before 1.0.0 do not write it): no charts over time.</p>")
        return "".join(out), a, None
    lines = []
    for w in sorted({r["worker"] for r in history}):
        rows = [r for r in history if r["worker"] == w]
        lines.append((f"worker {w}" + (f" ({rules[w]})" if w < len(rules) else ""), PALETTE[w % len(PALETTE)], [(r["time"], r["fewest"]) for r in rows if r.get("fewest") is not None]))
    smallest_size = min((r["fewest_size"] for r in history if r.get("fewest_size") is not None), default=None)
    out.append(svg_chart(lines, f"Fewest uncovered sets over time, one line per worker (at the smallest size of its session; {smallest_size} blocks at the end)", "fewest uncovered"))
    rates = step_rates(history)
    if rates:
        out.append(svg_chart([("all workers", PALETTE[2], rates)], "Steps per second, all workers (between samples of one session)", "steps per second"))
        out.append(f"<p>Mean over the samples: {esc(rate(sum(v for _, v in rates) / len(rates)))} steps per second.</p>")
    p = a["progress"]
    out.append("<h3>Time without progress</h3><p class='dim'>Progress: a smaller covering, or fewer uncovered sets at the smallest size; seen at the times of history.tsv.</p><ul>")
    if p["marks"]:
        if p["gaps"]:
            g, at = max(p["gaps"])
            out.append(f"<li>Longest time between two improvements: {esc(seconds(g))}, from {esc(seconds(at))}.</li>")
        out.append(f"<li>From the last improvement, at {esc(seconds(p['marks'][-1]))}, to the last row, at {esc(seconds(p['end']))}: {esc(seconds(max(0.0, p['end'] - p['marks'][-1])))}.</li>")
    else:
        out.append("<li>No improvement was seen.</li>")
    out.append("</ul><h3>Workers at their last row</h3>")
    rows = [(w, rules[w] if w < len(rules) else "-", r.get("size"), "-" if r.get("fewest") is None else f"{r['fewest']} @{r['fewest_size']}", r.get("restarts"), f"{r['steps']:,}")
            for w, r in sorted(p["final"].items())]
    out.append(html_table(("Worker", "Rule", "Size", "Fewest", "Restarts", "Steps"), rows, numeric=(0, 2, 4, 5)))
    return "".join(out), a, (p["final"], p["end"])


def html_report(folders):
    parts, by_rule, seeds = [], {}, []
    for f in folders:
        text, a, final = html_run(f)
        parts.append(text)
        seeds.append(a["seed"])
        add_rules(by_rule, a, final)
    n = len(folders)
    distinct = sorted({str(s) for s in seeds})
    head = ["<h1>OpenCovering run report</h1>",
            f"<p><b>{n} run{'s' if n != 1 else ''}, {len(distinct)} distinct seed{'s' if len(distinct) != 1 else ''}</b> ({esc(', '.join(distinct))}). "
            "Written by <code>tools/report.py --html</code> from the run folders, which it does not change.</p>"]
    if by_rule:
        head += ["<h2>By weight rule</h2>",
                 f"<p class='note'>These numbers describe these {n} run(s) only. <b>They do not show that one rule is better:</b> a random search needs many runs with "
                 "different seeds on the same cell before such a claim, and even then only for that cell.</p>",
                 html_table(RULE_HEAD, rule_rows(by_rule), numeric=(1, 2, 4, 5))]
    return ("<!DOCTYPE html>\n<html lang='en'><head><meta charset='utf-8'><meta name='viewport' content='width=device-width, initial-scale=1'>"
            "<meta name='color-scheme' content='light dark'><title>OpenCovering run report</title><style>" + CSS + "</style></head><body>"
            + "".join(head + parts) + "<p class='dim'>No script, no network, no other file.</p></body></html>\n")


def main():
    ap = argparse.ArgumentParser(description="Markdown or HTML report of OpenCovering run folders")
    ap.add_argument("folders", nargs="+", type=Path)
    ap.add_argument("--out", type=Path)
    ap.add_argument("--html", action="store_true", help="one self-contained HTML file instead of Markdown")
    a = ap.parse_args()
    folders = [f.resolve() for f in a.folders]
    for f in folders:
        if not (f / "log.jsonl").is_file():
            sys.exit(f"{f}: no log.jsonl")
    if a.out:
        out = a.out.resolve()
        if out.exists():
            sys.exit(f"{out} exists; give a new file")
        if any(f == out.parent or f in out.parents for f in folders):
            sys.exit("--out is inside a run folder; this program changes nothing there")
    if a.html:
        text = html_report(folders)
    else:
        parts, by_rule, seeds = [], {}, []
        for f in folders:
            lines, an, final = run_report(f)
            parts += lines
            seeds.append(an["seed"])
            add_rules(by_rule, an, final)
        n = len(folders)
        distinct = sorted({str(s) for s in seeds})
        head = ["# OpenCovering run report", "",
                f"**{n} run{'s' if n != 1 else ''}, {len(distinct)} distinct seed{'s' if len(distinct) != 1 else ''}** ({', '.join(distinct)}). Written by `tools/report.py` from the run folders, which it does not change.", ""]
        if by_rule:
            head += ["## By weight rule", "",
                     f"These numbers describe these {n} run(s) only. **They do not show that one rule is better:** a random search needs many runs with "
                     "different seeds on the same cell before such a claim, and even then only for that cell.", "",
                     "| " + " | ".join(RULE_HEAD) + " |", "|---|---:|---:|---|---:|---:|"]
            head += ["| " + " | ".join(str(x) for x in row) + " |" for row in rule_rows(by_rule)]
            head.append("")
        text = "\n".join(head + parts) + "\n"
    if a.out:
        try:
            with open(out, "x", encoding="utf-8", newline="\n") as f:
                f.write(text)
        except OSError as e:
            sys.exit(f"cannot write {out}: {e}")
    else:
        sys.stdout.write(text)


if __name__ == "__main__":
    main()
