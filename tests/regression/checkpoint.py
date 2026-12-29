# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Luiz Bizzio
# Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
"""Checkpoint formats 1 and 2, written from docs/CHECKPOINT_FORMAT.md and not from the engine. Functions only: reads bytes, starts no program.
Format 1 was written by 4c to 4e. Format 2 has two more fields: frozen and numerics. The file says which one it is.

container() examines the file, broken() the rules of section 1.4. broken() gives ALL rules that a state breaks, as pairs (field, reason).
The engine stops at the first one, so the field that it names must be among them.
pack() writes a file, so that the tests can change a field and give the file a new, right checksum.
"""
import array
import functools
import hashlib
import math
import struct

MAGIC, OLD_MAGIC, FORMAT = b"COVSCKPT", b"COVCKP06", 2
NONE = 1 << 30                                         # "no covering yet"
TEXTS = {"identity": 1 << 16, "configuration": 1 << 20, "session": 1 << 20}
FIELDS = [("worker", "i"), ("sessions", "I"), ("cap", "i"), ("b", "i"), ("rng", "4Q"), ("step", "Q"), ("accepted", "Q"), ("lastImprove", "Q"), ("restarts", "Q"), ("cycle", "Q"),
          ("usedSeconds", "d"), ("solved", "i"), ("best", "i"), ("aim", "i"), ("overallSize", "i"), ("overall", "i"), ("lineage", "*B"), ("eliteCover", "*B"), ("eliteHash", "32s"),
          ("frozenMasks", "*2Q"), ("frozen", "*Q"), ("frozenStalls", "i"), ("bestPts", "*B"), ("tabu", "*Q"), ("pts", "*B"), ("unc", "*I"), ("weights", "*i"), ("useWeights", "B"), ("localMin", "B"),
          ("wcap", "i"), ("forgetEps", "d"), ("delta", "d"), ("rescales", "Q"), ("abandons", "Q"), ("attemptStart", "Q"), ("uRef", "q"), ("nwPhase", "B"), ("phaseSwitchStep", "Q"),
          ("stamp", "*Q"), ("th", "Q"), ("groupLeft", "i"), ("groupTemperature", "f"), ("numerics", "32s"), ("uncSum", "Q"), ("uncN", "Q"), ("pairEvals", "Q"), ("uncEvals", "Q"), ("halvings", "Q")]
FORM = dict(FIELDS)
SECOND = ("frozen", "numerics")                        # only in format 2
NEW = ("worker", "sessions", "eliteHash", "frozen", "groupLeft", "groupTemperature", "numerics", "uncSum", "uncN", "pairEvals", "uncEvals", "halvings")      # not in COVCKP06
CODES = {"B": "B", "I": "I", "i": "i", "Q": "Q", "2Q": "Q"}


class Refused(Exception):
    """field: the part of the file that must be named."""
    def __init__(self, field, reason):
        super().__init__(f"{field}: {reason}")
        self.field = field


# ---- container -------------------------------------------------------------------------------

def layout(data):
    """Name -> (position, length in bytes) of every part of the file. Lists and texts without their length. Every byte belongs to one part."""
    version = head(data)
    out, at, end = {"identifier": (0, 8), "format": (8, 4), "length": (12, 8)}, 20, len(data) - 32
    for name, limit in TEXTS.items():
        if at + 8 > end: raise Refused(name, "the file ends before it")
        n, = struct.unpack_from("<Q", data, at)
        if n > limit or n > end - at - 8: raise Refused(name, "length")
        out[name] = (at + 8, n)
        at += 8 + n
    for name, form in FIELDS:
        if version == 1 and name in SECOND: continue
        n, count = struct.calcsize("<" + form.lstrip("*")), 1
        if form[0] == "*":
            if at + 8 > end: raise Refused(name, "the file ends before it")
            count, = struct.unpack_from("<Q", data, at)
            at += 8
        if n * count > end - at: raise Refused(name, "the file ends before it")
        out[name] = (at, n * count)
        at += n * count
    if at != end: raise Refused("end", f"{end - at} bytes after the state")
    return {**out, "checksum": (at, 32)}


def head(data):
    """Identifier, format number and length. Returns the format number."""
    if data[:8] != MAGIC: raise Refused("identifier", "not a checkpoint of format 1 or 2")
    if len(data) < 52: raise Refused("length", "too short")
    version, size = struct.unpack_from("<IQ", data, 8)
    if version not in (1, FORMAT): raise Refused("format", f"format number {version}")
    if size != len(data): raise Refused("length", f"{len(data)} bytes, the file says {size}")
    return version


def container(data):
    """Everything up to the checksum, then the parts, in the order of section 7."""
    head(data)
    if hashlib.sha256(data[:-32]).digest() != data[-32:]: raise Refused("checksum", "another content")
    return parts(data)


def parts(data):
    """Name -> raw bytes of each part, without looking at their meaning."""
    return {name: data[at:at + n] for name, (at, n) in layout(data).items()}


def pack(raw, checksum=None):
    """A file from raw parts, with a right length and checksum. Without the fields of format 2 it is a file of format 1."""
    version = FORMAT if "frozen" in raw else 1
    body = b"".join(struct.pack("<Q", len(raw[name])) + raw[name] for name in TEXTS)
    for name, form in FIELDS:
        if version == 1 and name in SECOND: continue
        if form[0] == "*": body += struct.pack("<Q", len(raw[name]) // struct.calcsize("<" + form[1:]))
        body += raw[name]
    data = MAGIC + struct.pack("<IQ", version, 20 + len(body) + 32) + body
    return data + (checksum or hashlib.sha256(data).digest())


def seal(data): return data[:-32] + hashlib.sha256(data[:-32]).digest()


def value(name, raw):
    form = FORM[name]
    if form[0] == "*":
        a = array.array(CODES[form[1:]])
        a.frombytes(raw)
        return a
    x = struct.unpack("<" + form, raw)
    return x if len(x) > 1 else x[0]


def lines(text):
    """name -> list of values, in the order of the text."""
    out = {}
    for line in text.decode("utf-8").splitlines():
        name, _, x = line.partition("=")
        out.setdefault(name, []).append(x)
    return out


def unpack(data):
    """Values of the state, and the three texts as dictionaries. Raises Refused if the container is not right."""
    raw = container(data)
    return {name: value(name, raw[name]) for name in FORM if name in raw}, {name: lines(raw[name]) for name in TEXTS}


# ---- own count -------------------------------------------------------------------------------

def uncovered(blocks, v, t):
    """Numbers of the uncovered t-sets, in the order of the engine: by the last point, then the one before it, then the first."""
    inc = [0] * v
    for n, block in enumerate(blocks):
        for p in block: inc[p] |= 1 << n
    out, r = [], 0
    if t == 2:
        for b in range(v):
            for a in range(b):
                if not inc[a] & inc[b]: out.append(r)
                r += 1
        return out
    for c in range(v):
        for b in range(c):
            pair = inc[b] & inc[c]
            if not pair: out.extend(range(r, r + b))
            else:
                for a in range(b):
                    if not inc[a] & pair: out.append(r + a)
            r += b
    return out


# ---- texts -----------------------------------------------------------------------------------

MAY_DIFFER = ("max_steps", "seconds", "report", "checkpoint", "priority", "audit", "dir", "resume", "screen")            # section 2: not in the configuration
NOT_STORED = ("exact_r", "exact_tries", "exact_nodes", "exact_max_unc", "shrink_tries")                        # refused with any value
FILES = ("child", "parent", "planes")


def configuration(options, inputs):
    """The configuration text of a run, from the options and the input files in its start event (compare.read_log: decimal numbers are texts)."""
    out = []
    for name, x in options.items():
        if name in MAY_DIFFER + NOT_STORED: continue
        if name in FILES: values = [f"{f['bytes']} {f['sha256']}" for f in inputs if f["option"] == name] or ["none"]
        elif isinstance(x, list): values = [",".join(x) or "none"]
        else: values = ["none" if x is None else str(int(x)) if isinstance(x, bool) else str(x)]
        out += [f"{name.replace('_', '-')}={value}" for value in values]
    return ("\n".join(out) + "\n").encode()


def identity(start):
    """The identity text, from the start event."""
    return "".join(f"{name}={start[key]}\n" for name, key in (("program", "program"), ("version", "version"), ("variant", "build_variant"), ("source_tree_hash", "source_tree_hash"),
                                                              ("compiler", "compiler"), ("compiler_options", "compiler_options"))).encode()


def old_fields(raw):
    """v, k, t and seed as they stood in COVCKP06, from the configuration."""
    o = lines(raw["configuration"])
    return {**{name: struct.pack("<i", int(o[name][0])) for name in "vkt"}, "seed": struct.pack("<Q", int(o["seed"][0]))}


def rows(data, k): return [tuple(data[i:i + k]) for i in range(0, len(data), k)]
def rising(block, v): return all(a < b for a, b in zip(block, block[1:])) and block[-1] < v
def text_of(blocks): return "".join(" ".join(str(p + 1) for p in block) + "\n" for block in sorted(blocks)).encode()


# ---- rules -----------------------------------------------------------------------------------

def rule_of(o, worker):
    """Weight rule of a worker: useWeights, localMin, wcap, forgetEps."""
    mixed = o["mix"] == "1" and worker % 2 == 1
    out = [o["weights"] == "1", o["local-min"] == "1" and not mixed, 1 << 20 if mixed else int(o["wcap"]), -1.0]
    if o["forget"] != "none": out[2:] = [1 << 20, float(o["forget"])]
    if o["portfolio"] != "none":
        names = o["portfolio"].split(",")
        name = names[worker % len(names)]
        out = [name != "nw", True, 8, -1.0]
        if name in ("u1", "u0"): out[1:3] = [name == "u1", 1 << 20]
        elif name[0] == "c": out[2] = int(name[1:])
        elif name[0] in "fg": out[1:] = [name[0] == "f", 1 << 20, float(name[1:])]
    return out


def temperature(o, done):
    """Temperature of a group that begins `done` steps after the cycle, as a 32-bit number."""
    share = 1.0 if o["stall"] == "none" else min(1.0, done / int(o["stall"]))
    t0, t1 = float(o["t0"]), float(o["t1"])
    return struct.unpack("<f", struct.pack("<f", t0 * math.pow(t1 / t0, share)))[0]


LONGEST = 1 << 20                                      # group starts in the fingerprint


@functools.lru_cache(None)
def numerics(t0, t1, stall):
    """Fingerprint of the numerical results that annealing uses: SHA-256 of the 4,096 numbers -ln((i + 1/2) / 4096) and of the temperature
    of the group starts 0, 1024, 2048, ... up to stall, all as 32-bit numbers. At most 2^20 group starts. Without stall there is one
    temperature. log and pow are those of the C library that Python uses: on Windows the same one as that of the engine."""
    starts = 1 if stall == "none" else min(int(stall) // 1024 + 1, LONGEST)
    table = struct.pack("<4096f", *(-math.log((i + 0.5) / 4096) for i in range(4096)))
    o = {"t0": t0, "t1": t1, "stall": stall}
    return hashlib.sha256(table + struct.pack(f"<{starts}f", *(temperature(o, 1024 * n) for n in range(starts)))).digest()


def points(block): return sum(1 << p for p in block)


def with_second(raw, frozen=None):
    """The parts of a file of format 1 with the fields of format 2. frozen: numbers of the frozen places. Not given: every place whose
    block is in frozenMasks. This is right only if no free block is equal to a frozen one."""
    if "frozen" in raw: return raw
    o, cap, b = {n: x[0] for n, x in lines(raw["configuration"]).items()}, value("cap", raw["cap"]), value("b", raw["b"])
    masks = {x | y << 64 for x, y in struct.iter_unpack("<2Q", raw["frozenMasks"])}
    if frozen is None: frozen = [i for i, x in enumerate(rows(raw["pts"], 32)[:b]) if points(x[:int(o["k"])]) in masks]
    return {**raw, "frozen": sum(1 << i for i in frozen).to_bytes((cap + 63) // 64 * 8, "little"), "numerics": numerics(o["t0"], o["t1"], o["stall"]) if o["algo"] == "sa" else bytes(32)}


def broken(s, configuration, worker, cap):
    """All rules of section 1.4 that this state breaks. worker: number in the file name. cap: from the files and the options."""
    out, o = [], {name: x[0] for name, x in configuration.items()}
    v, k, t = int(o["v"]), int(o["k"]), int(o["t"])
    n, stride = math.comb(v, t), (v + 15) // 16 * 16
    step, b, annealing = s["step"], s["b"], o["algo"] == "sa"
    weights, local_min, wcap, forget = rule_of(o, worker)
    w0 = int(o["w0"])

    def rule(field, good, reason):
        if not good: out.append((field, reason))
        return good
    rule("worker", s["worker"] == worker, "number of the worker")
    rule("sessions", 1 <= s["sessions"] < 2**32 - 1, "none, or a number that cannot grow")
    if not rule("cap", s["cap"] == cap, "places for blocks"): return out
    size = rule("b", 1 <= b <= cap, "number of blocks")
    rule("rng", any(s["rng"]), "all zero")
    for name in ("lastImprove", "cycle", "attemptStart", "phaseSwitchStep"): rule(name, s[name] <= step, "after the present step")
    rule("lastImprove", s["lastImprove"] >= s["cycle"], "before the cycle")
    rule("accepted", s["accepted"] <= step, "more than steps")
    rule("usedSeconds", math.isfinite(s["usedSeconds"]) and s["usedSeconds"] >= 0, "not a time")
    blocks, missing = None, None
    if rule("pts", len(s["pts"]) == 32 * cap, "length") and size:
        places = rows(s["pts"], 32)
        if rule("pts", all(rising(x[:k], v) and not any(x[k:]) for x in places[:b]) and not any(map(any, places[b:])), "not blocks, or not zero"):
            blocks = [x[:k] for x in places[:b]]
            missing = uncovered(blocks, v, t)
    if rule("unc", len(s["unc"]) <= n and all(x < n for x in s["unc"]) and len(set(s["unc"])) == len(s["unc"]), "not different sets") and blocks:
        rule("unc", sorted(s["unc"]) == missing, "not the uncovered sets")
    if rule("weights", len(s["weights"]) == n, "length"):
        rule("weights", min(s["weights"]) >= w0 and max(s["weights"]) < wcap, "range")
        if annealing or not weights: rule("weights", set(s["weights"]) == {w0}, "changed without a rule")
    if rule("tabu", len(s["tabu"]) == cap * stride, "length"):
        rule("tabu", max(s["tabu"]) <= (0 if annealing else step + int(o["tenure"]) + 3), "too late")
        if size: rule("tabu", not any(s["tabu"][b * stride:]), "unused row")
    if rule("stamp", len(s["stamp"]) == cap, "length"): rule("stamp", max(s["stamp"]) <= (step if o["tie-age"] == "1" else 0), "too late")
    if size and rule("bestPts", len(s["bestPts"]) == b * k and all(rising(x, v) for x in rows(s["bestPts"], k)), "not blocks"):
        rule("bestPts", len(uncovered(rows(s["bestPts"], k), v, t)) == s["best"], "another number of uncovered sets than best")
    elite, nothing = rows(s["eliteCover"], k), s["solved"] == NONE
    if rule("solved", nothing or 1 <= s["solved"] <= cap, "number of blocks"):
        good = len(s["eliteCover"]) == (0 if nothing else s["solved"] * k) and all(rising(x, v) for x in elite) and all(x < y for x, y in zip(elite, elite[1:]))
        if rule("eliteCover", good, "not `solved` different blocks") and elite: rule("eliteCover", not uncovered(elite, v, t), "not a covering")
        if len(s["unc"]): rule("solved", nothing or s["solved"] > int(o["target"]), "the target was reached, but the search is open")
        if len(s["lineage"]): rule("lineage", not nothing and s["solved"] * k <= len(s["lineage"]), "without a recorded covering, or smaller than the smallest one")
        if good: rule("eliteHash", s["eliteHash"] == (hashlib.sha256(text_of(elite)).digest() if elite else bytes(32)), "hash")
    last = rows(s["lineage"], k)
    if last and rule("lineage", len(s["lineage"]) == (s["aim"] + 1) * k and all(rising(x, v) for x in last) and all(x < y for x, y in zip(last, last[1:])), "not aim + 1 different blocks"):
        rule("lineage", not uncovered(last, v, t), "not a covering")
    frozen = [x | y << 64 for x, y in zip(s["frozenMasks"][::2], s["frozenMasks"][1::2])]
    keys = list(zip(s["frozenMasks"][::2], s["frozenMasks"][1::2]))
    rule("frozenMasks", all(x < y for x, y in zip(keys, keys[1:])) and all(x.bit_count() == k and not x >> v for x in frozen) and (not frozen or float(o["freeze"]) > 0), "not rising blocks")
    if "frozen" in s and rule("frozen", len(s["frozen"]) == (cap + 63) // 64, "length"):
        places = [i for i in range(64 * len(s["frozen"])) if s["frozen"][i // 64] >> i % 64 & 1]
        rule("frozen", not size or all(i < b for i in places), "a place without a block")
        if blocks: rule("frozen", all(i >= b or points(blocks[i]) in frozen for i in places), "a block that is not in frozenMasks")
        rule("frozen", len(places) < b or annealing and o["kick"] == "0", "no free place")
    if s["best"] == 0 and blocks: rule("bestPts", rows(s["bestPts"], k) == blocks, "best is 0, but these are not the present blocks")
    rule("frozenStalls", 0 <= s["frozenStalls"] <= int(o["freeze-stalls"]), "range")
    rule("overallSize", max(1, int(o["target"])) <= s["overallSize"] <= cap, "range, or below the target")
    rule("overall", 0 <= s["overall"] <= n, "range")
    rule("aim", 0 <= s["aim"] <= cap, "range")
    rule("best", 0 <= s["best"] <= n, "range")
    if len(s["unc"]):
        rule("aim", s["aim"] == b and s["aim"] >= int(o["target"]), "not the number of blocks, or below the target")
        rule("best", s["best"] >= 1, "0 with uncovered sets")
        rule("overall", s["overall"] >= 1, "0 with uncovered sets")
        rule("overallSize", s["overallSize"] <= s["aim"], "above aim")
        if s["overallSize"] == s["aim"]: rule("overall", s["overall"] <= s["best"], "above best")
    else: rule("groupLeft", s["groupLeft"] == 0, "open without uncovered sets")
    for name, expected in zip(("useWeights", "localMin", "wcap", "forgetEps"), (weights, local_min, wcap, forget)): rule(name, s[name] == expected, "not the rule of this worker")
    rule("delta", 1 <= s["delta"] < 4096 and (forget >= 0 or s["delta"] == 1), "range")
    rule("uRef", 0 <= s["uRef"] <= n, "range")
    phases = o["nw-until-unc"] != "none" or o["nw-until-stall"] != "none"
    rule("nwPhase", s["nwPhase"] == 0 or s["nwPhase"] == 1 and phases, "no first phase in the options")
    if s["nwPhase"] == 1: rule("phaseSwitchStep", s["phaseSwitchStep"] == 0, "not 0 in the first phase")
    if rule("groupLeft", 0 <= s["groupLeft"] <= (1023 if annealing else 0), "range"):
        if s["groupLeft"] == 0: rule("groupTemperature", s["groupTemperature"] == 0 and math.copysign(1, s["groupTemperature"]) > 0, "not 0")
        else:
            begin = step - (1024 - s["groupLeft"])
            if rule("groupLeft", begin >= s["cycle"], "the group began before the cycle"): rule("groupTemperature", s["groupTemperature"] == temperature(o, begin - s["cycle"]), "another temperature")
    if annealing and len(s["unc"]) and 0 <= s["groupLeft"] <= 1023:      # N4-04-12: every group begins a multiple of 1,024 steps after the cycle, and before --stall
        begin = step - (1024 - s["groupLeft"] if s["groupLeft"] else 0) - s["cycle"]
        if rule("groupLeft", begin >= 0 and begin % 1024 == 0, "the group begins at another place"): rule("cycle", o["stall"] == "none" or begin < int(o["stall"]), "no restart after --stall steps")
    rule("uncN", -(-step // 1024) <= s["uncN"] <= step if annealing else s["uncN"] == step, "number of samples")
    rule("uncSum", s["uncN"] <= s["uncSum"] <= s["uncN"] * n or s["uncN"] > (2**64 - 1) // n, "not possible for this number of samples")
    if "numerics" in s: rule("numerics", s["numerics"] == (numerics(o["t0"], o["t1"], o["stall"]) if annealing else bytes(32)), "another library, or another computer")
    return out


if __name__ == "__main__": print(__doc__)
