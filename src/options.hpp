// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Luiz Bizzio
// Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
// The table of all options, and the strict reading of their values (N1-05, N1-11, N1-23, N1-25, N1-29).
//
// Every default stands here and nowhere else: Config takes its first values from this table, and the help is written from it.
// `opencovering help` prints this table for readers.
#pragma once
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

enum class Kind { whole, decimal, flag, choice, text, file, rules };
inline const char* kindName(Kind k) {
    switch (k) {
        case Kind::whole: return "whole";
        case Kind::decimal: return "decimal";
        case Kind::flag: return "switch";
        case Kind::choice: return "choice";
        case Kind::text: return "text";
        case Kind::file: return "file";
        default: return "rules";
    }
}

struct OptionRow {
    const char *command, *name;
    Kind kind;
    const char *def, *defSa;      // default, and another one for --algo sa. Empty: none
    const char *low, *high;       // ends of the range; for a choice, `low` holds the words
    const char* algo;             // "wls" or "sa" if the option acts only with this algorithm
    bool required, repeat;
    const char* refused;          // reason, if the option is refused with any value
    const char* meaning;
};

// The exact repair was taken out of the search in phase 2. Its code stays (R-09), but nothing calls it during a search.
inline constexpr const char* NO_EFFECT = "it has no effect in this program";

inline constexpr OptionRow OPTION_TABLE[] = {
    // command, name, type, default, default for sa, lowest, highest, algorithm, required, repeatable, refused, meaning
    {"search", "v", Kind::whole, "", "", "4", "127", "", true, false, "", "points; t < k < v"},
    {"search", "k", Kind::whole, "", "", "3", "32", "", true, false, "", "points of a block"},
    {"search", "t", Kind::whole, "3", "", "2", "3", "", false, false, "", "every t points must be in a block"},
    {"search", "target", Kind::whole, "", "", "1", "65534", "", true, false, "", "stop at this number of blocks"},
    {"search", "lowest-target", Kind::whole, "", "", "1", "65534", "", true, false, "", "smallest number of blocks that you accept. A target below it is refused; a covering below it is kept and stops all workers"},
    {"search", "dir", Kind::text, "", "", "", "", "", true, false, "", "a new folder for this search; the program deletes its own temporary files (*.tmp) there"},
    {"search", "start", Kind::whole, "", "", "1", "65534", "", false, false, "", "first number of blocks. Not given: one block below the starting covering; with --init random the target"},
    {"search", "init", Kind::choice, "", "", "child,pad,greedy,exact,random", "", "", false, false, "", "starting point. Not given: child, exact or random, by the files that are given"},
    {"search", "child", Kind::file, "", "", "", "", "", false, true, "", "blocks on v points; may be incomplete"},
    {"search", "parent", Kind::file, "", "", "", "", "", false, true, "", "covering on v+1 points, for pad, greedy and exact"},
    {"search", "algo", Kind::choice, "wls", "", "wls,sa", "", "", false, false, "", "weighted local search or simulated annealing"},
    {"search", "threads", Kind::whole, "1", "", "1", "256", "", false, false, "", "independent workers"},
    {"search", "seed", Kind::whole, "1", "", "0", "9223372036854775807", "", false, false, "", "start of the random numbers"},
    {"search", "seconds", Kind::decimal, "0", "", "0", "1000000000", "", false, false, "", "time limit of the session; 0: none"},
    {"search", "max-steps", Kind::whole, "0", "", "0", "9007199254740991", "", false, false, "", "step limit of each worker, counted over all sessions. If it ends a worker, then exactly at step N, or without a move if a resume begins at N or later. Another reason can end it before. 0: none"},
    {"search", "stall", Kind::whole, "200000", "200000000", "0", "9007199254740991", "", false, false, "", "wls: moves without a new best before a restart; sa: proposals of a cooling cycle; 0: no restart"},
    {"search", "reinit", Kind::decimal, "0.1", "", "0", "1", "", false, false, "", "probability that a restart takes a new starting point"},
    {"search", "redrop", Kind::decimal, "0.45", "", "0", "1", "", false, false, "", "probability that a restart returns to the last covering; otherwise a kick"},
    {"search", "drift", Kind::whole, "20000", "", "0", "1000000000", "", false, false, "", "random proposals that move free seats before a drop. They cannot be interrupted"},
    {"search", "kick", Kind::whole, "3", "", "0", "65534", "", false, false, "", "blocks changed by a kick"},
    {"search", "pool", Kind::whole, "8", "", "1", "65534", "", false, false, "", "a dropped block is one of the N with fewest private sets"},
    {"search", "weights", Kind::flag, "1", "", "0", "1", "wls", false, false, "", "weights on the uncovered sets"},
    {"search", "local-min", Kind::flag, "1", "", "0", "1", "wls", false, false, "", "1: weights rise only when no move improves"},
    {"search", "wcap", Kind::whole, "8", "", "4", "1048576", "wls", false, false, "", "cap of the weights; 1048576: none"},
    {"search", "tenure", Kind::whole, "7", "", "0", "1000000000", "wls", false, false, "", "moves for which a point may not return, plus 0 to 3 at random"},
    {"search", "noise", Kind::decimal, "0.05", "", "0", "1", "wls", false, false, "", "probability of a set chosen without regard to its weight"},
    {"search", "t0", Kind::decimal, "0.6", "", "0.000000001", "1000000000", "sa", false, false, "", "start temperature"},
    {"search", "t1", Kind::decimal, "0.2", "", "0.000000001", "1000000000", "sa", false, false, "", "end temperature"},
    {"search", "resume", Kind::flag, "0", "", "0", "1", "", false, false, "", "continue from the checkpoints in the folder"},
    {"search", "checkpoint", Kind::decimal, "60", "", "0", "1000000000", "", false, false, "", "seconds between two checkpoints"},
    {"search", "report", Kind::decimal, "60", "", "0", "1000000000", "", false, false, "", "seconds between two progress lines"},
    {"search", "race", Kind::flag, "1", "", "0", "1", "", false, false, "", "1: all workers stop when one reaches the target"},
    {"search", "exact-r", Kind::whole, "5", "", "0", "32", "", false, false, NO_EFFECT, "no effect"},
    {"search", "exact-tries", Kind::whole, "300", "", "0", "1000000000", "", false, false, NO_EFFECT, "no effect"},
    {"search", "exact-nodes", Kind::whole, "3000", "", "0", "9007199254740991", "", false, false, NO_EFFECT, "no effect"},
    {"search", "exact-max-unc", Kind::whole, "40", "", "0", "1000000000", "", false, false, NO_EFFECT, "no effect"},
    {"search", "shrink-tries", Kind::whole, "300", "", "0", "1000000000", "", false, false, NO_EFFECT, "no effect"},
    {"search", "priority", Kind::choice, "normal", "", "low,normal", "", "", false, false, "", "priority of the process"},
    {"search", "audit", Kind::whole, "0", "", "0", "9007199254740991", "", false, false, "", "full check of the state every N steps; 0: none. Slow"},
    {"search", "aspire", Kind::flag, "0", "", "0", "1", "wls", false, false, "", "a closed move is allowed if it completes the covering"},
    {"search", "elite", Kind::decimal, "0", "", "0", "1", "", false, false, "", "share of the returns that go to the smallest covering of the worker"},
    {"search", "mix", Kind::flag, "0", "", "0", "1", "wls", false, false, "", "every second worker uses weights without a cap"},
    {"search", "freeze", Kind::decimal, "0", "", "0", "1", "", false, false, "", "blocks with at least this share of private sets are not changed; 0: none"},
    {"search", "freeze-stalls", Kind::whole, "20", "", "1", "1000000000", "", false, false, "", "restarts after which frozen blocks are released"},
    {"search", "keep-weights", Kind::whole, "0", "", "0", "2", "wls", false, false, "", "at a return: 0 new weights, 1 kept, 2 halved"},
    {"search", "drop-weighted", Kind::flag, "0", "", "0", "1", "", false, false, "", "blocks are dropped by private weight instead of private sets"},
    {"search", "tie-age", Kind::flag, "0", "", "0", "1", "wls", false, false, "", "of equal moves, that of the block with the oldest mark. A move marks its block with its step. One kind does not: if no free block holds all points but one of the chosen set, a block is overwritten and keeps its old mark. A new start and a return to an earlier state set all marks to 0"},
    {"search", "drop-hard", Kind::flag, "0", "", "0", "1", "", false, false, "", "t = 3: blocks with fewest hard private sets are dropped first. It can act only if blocks are dropped from an incomplete set of blocks"},
    {"search", "w0", Kind::whole, "1", "", "1", "65536", "", false, false, "", "first weight of every set; above 1 only with --wcap 1048576"},
    {"search", "planes", Kind::file, "", "", "", "", "wls", false, false, "", "sets of points, one in a line; a block that holds a whole set keeps it"},
    {"search", "trace", Kind::whole, "0", "", "0", "9007199254740991", "wls", false, false, "", "line in trace_W.csv every N steps, W is the worker; after a resume in trace_W_sS.csv, S is the session. If the name is taken, _2, _3 and so on come before .csv. 0: none"},
    {"search", "portfolio", Kind::rules, "", "", "", "", "wls", false, false, "", "weight rule of each worker, with commas: cN (cap N, 4 to 1048576), u1, u0 (no cap, with and without --local-min), nw (no weights), fE, gE (forgetting, E from 0 to 0.5)"},
    {"search", "forget", Kind::decimal, "", "", "0", "0.5", "wls", false, false, "", "forgetting rate of the weights"},
    {"search", "abandon", Kind::whole, "0", "", "0", "9007199254740991", "wls", false, false, "", "steps after which an attempt is given up; 0: none"},
    {"search", "abandon-grow", Kind::decimal, "0", "", "0", "1000000000", "wls", false, false, "", "an attempt is given up when the uncovered sets grow by this factor; 0: never"},
    {"search", "abandon-floor", Kind::whole, "50", "", "1", "1000000000", "wls", false, false, "", "smallest number of sets from which --abandon-grow counts"},
    {"search", "level-wls2", Kind::flag, "0", "", "0", "1", "wls", false, false, "", "a new level keeps weights and the list of closed moves, as in wls2"},
    {"search", "gain-eval", Kind::choice, "uncov", "", "uncov,pairs,auto", "", "wls", false, false, "", "how gains are added up; pairs and auto need the optimized program. The moves are equal"},
    {"search", "nw-until-unc", Kind::whole, "", "", "0", "1000000000", "wls", false, false, "", "first phase without weights, until so few uncovered sets are left"},
    {"search", "nw-until-stall", Kind::whole, "0", "", "0", "9007199254740991", "wls", false, false, "", "first phase without weights, until so many steps without a new best; 0: none"},
    {"search", "screen", Kind::choice, "auto", "", "auto,live,plain", "", "", false, false, "", "the live screen on a terminal (auto), also into a file or a pipe (live), or plain lines for scripts (plain); see docs/TERMINAL_SCREEN.md"},
    {"profile", "pv", Kind::whole, "", "", "3", "128", "", true, false, "", "points of the parent; t <= k < pv"},
    {"profile", "k", Kind::whole, "", "", "2", "32", "", true, false, "", "points of a block"},
    {"profile", "t", Kind::whole, "3", "", "2", "3", "", false, false, "", "every t points must be in a block"},
    {"profile", "parent", Kind::file, "", "", "", "", "", true, false, "", "covering on pv points"},
    {"profile", "lowest-target", Kind::whole, "", "", "1", "65534", "", true, false, "", "smallest number of blocks that you accept on pv-1 points"},
    {"profile", "out", Kind::text, "", "", "", "", "", false, false, "", "table of all pairs (CSV). The coverings stand beside it, or in the current folder if --out is not given"},
    {"profile", "top", Kind::whole, "48", "", "0", "1000000000", "", false, false, "", "number of pairs that are solved"},
    {"profile", "nodes", Kind::whole, "200000", "", "0", "9007199254740991", "", false, false, "", "limit of nodes for each pair"},
    {"profile", "seed", Kind::whole, "1", "", "0", "9223372036854775807", "", false, false, "", "start of the random numbers"},
    {"selftest", "seed", Kind::whole, "1", "", "0", "9223372036854775807", "", false, false, "", "start of the random numbers"},
    {"selftest", "dir", Kind::text, "", "", "", "", "", false, false, "", "folder of the self-test. Not given: a new folder in the temporary folder, which is kept"},
    {"bench", "threads", Kind::whole, "0", "", "0", "256", "", false, false, "", "workers; 0: all hardware threads"},
    {"bench", "dir", Kind::text, "", "", "", "", "", false, false, "", "new folder of the run. Not given: a new folder in the temporary folder, which is kept"},
    {"bench", "screen", Kind::choice, "auto", "", "auto,live,plain", "", "", false, false, "", "the live screen on a terminal (auto), also into a file or a pipe (live), or plain lines for scripts (plain); see docs/TERMINAL_SCREEN.md"},
    {"bench", "scale", Kind::flag, "0", "", "0", "1", "", false, false, "", "1: also 1, 2, 4, 8 ... workers up to --threads, 10 seconds each, and a table of the gain over one worker"},
};

// ---- values ----------------------------------------------------------------------------------

inline double decimalOf(const char* s) { double x = 0; std::from_chars(s, s + std::char_traits<char>::length(s), x); return x; }
inline uint64_t wholeOf(const char* s) { uint64_t x = 0; std::from_chars(s, s + std::char_traits<char>::length(s), x); return x; }

// Reads the whole text or gives the reason why not. "" means: read.
inline std::string readWhole(const std::string& s, const char* low, const char* high, int64_t& x) {
    if (s.empty() || !std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; })) return "a whole number is needed, digits only";
    uint64_t n = 0;
    if (std::from_chars(s.data(), s.data() + s.size(), n).ec != std::errc{} || n < wholeOf(low) || n > wholeOf(high)) return std::string("the range is ") + low + " to " + high;
    x = (int64_t)n;
    return "";
}
inline std::string readDecimal(const std::string& s, const char* low, const char* high, double& x) {
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    const char* end = s.data() + s.size();
    double n = 0;
    std::from_chars_result r{s.data(), std::errc::invalid_argument};
    if (!s.empty() && (digit(s[0]) || (s[0] == '.' && s.size() > 1 && digit(s[1])))) r = std::from_chars(s.data(), end, n);      // so no sign, "nan" or "inf"
    if (r.ec == std::errc::invalid_argument || r.ptr != end) return "a decimal number is needed, for example 0.25";
    if (r.ec != std::errc{} || !std::isfinite(n) || n < decimalOf(low) || n > decimalOf(high)) return std::string("the range is ") + low + " to " + high;
    x = n;
    return "";
}

[[noreturn]] inline void badValue(const std::string& name, const std::string& value, const std::string& reason) {
    throw std::runtime_error("--" + name + " " + (value.empty() ? "\"\"" : value) + ": " + reason);
}

struct Options {
    std::string command;                                   // search, profile, selftest or bench
    std::map<std::string, std::vector<std::string>> kv;    // the options that were given
    std::string line;

    static const OptionRow* find(const std::string& command, const std::string& name) {
        for (const OptionRow& r : OPTION_TABLE) if (command == r.command && name == r.name) return &r;
        return nullptr;
    }
    static const OptionRow& row(const std::string& command, const std::string& name) {
        const OptionRow* r = find(command, name);
        if (!r) throw std::runtime_error("internal error: no option --" + name + " for " + command);
        return *r;
    }
    // Why a value is refused, or "".
    static std::string problem(const OptionRow& r, const std::string& value) {
        int64_t i;
        double d;
        switch (r.kind) {
            case Kind::whole: return readWhole(value, r.low, r.high, i);
            case Kind::decimal: return readDecimal(value, r.low, r.high, d);
            case Kind::flag: return value == "0" || value == "1" ? "" : "only 0 or 1";
            case Kind::choice: {
                const std::string all = std::string(",") + r.low + ",";
                return !value.empty() && value.find(',') == std::string::npos && all.find("," + value + ",") != std::string::npos ? "" : std::string("only one of ") + r.low;
            }
            default: return value.empty() ? "empty" : "";  // the files and rules are examined where they are used
        }
    }
    static std::string hint(const std::string& command, const std::string& name) {
        if (command == "search" && (name == "v" || name == "k" || name == "t")) return " (need t in {2,3}, t < k < v < 128, k <= 32)";
        if (command == "search" && (name == "target" || name == "start")) return " (need 1 <= target <= start)";
        return "";
    }
    static Options parse(const std::string& command, int argc, char** argv, int from) {
        Options o;
        o.command = command;
        for (int i = from; i < argc; ++i) {
            std::string a = argv[i];
            if (a.rfind("--", 0) != 0) throw std::runtime_error("unexpected argument " + a);
            a = a.substr(2);
            const OptionRow* r = find(command, a);
            if (!r) throw std::runtime_error("unknown option --" + a);
            if (i + 1 >= argc) throw std::runtime_error("--" + a + " needs a value");
            const std::string value = argv[++i];
            if (value.rfind("--", 0) == 0) throw std::runtime_error("--" + a + " needs a value, not " + value);
            const std::string p = problem(*r, value);
            if (!p.empty()) badValue(a, value, p + hint(command, a));
            if (o.has(a) && !r->repeat) throw std::runtime_error("--" + a + " is given twice");
            o.kv[a].push_back(value);
            o.line += " --" + a + " " + value;
        }
        for (const OptionRow& r : OPTION_TABLE)
            if (command == r.command && r.required && !o.has(r.name)) throw std::runtime_error(std::string("--") + r.name + " is required" + hint(command, r.name));
        return o;
    }
    bool has(const std::string& name) const { return kv.count(name) > 0; }
    // The given value or the default. Asking for a value that does not exist is an error of the program.
    std::string text(const std::string& name) const {
        if (has(name)) return kv.at(name).back();
        const OptionRow& r = row(command, name);
        const std::string value = *r.defSa && has("algo") && kv.at("algo").back() == "sa" ? r.defSa : r.def;
        if (value.empty()) throw std::runtime_error("internal error: --" + name + " has no default");
        return value;
    }
    int64_t whole(const std::string& name) const {
        const OptionRow& r = row(command, name);
        int64_t x = 0;
        const std::string value = text(name), p = readWhole(value, r.low, r.high, x);
        if (r.kind != Kind::whole || !p.empty()) badValue(name, value, p);
        return x;
    }
    double decimal(const std::string& name) const {
        const OptionRow& r = row(command, name);
        double x = 0;
        const std::string value = text(name), p = readDecimal(value, r.low, r.high, x);
        if (r.kind != Kind::decimal || !p.empty()) badValue(name, value, p);
        return x;
    }
    bool flag(const std::string& name) const {
        if (row(command, name).kind != Kind::flag) throw std::runtime_error("internal error: --" + name + " is no switch");
        return text(name) == "1";
    }
    std::vector<std::string> list(const std::string& name) const { return has(name) ? kv.at(name) : std::vector<std::string>{}; }
};

// The defaults of a search, for the first values of Config and Rule.
namespace defaults {
inline const Options& search() { static const Options o = [] { Options x; x.command = "search"; return x; }(); return o; }
inline int64_t whole(const char* name) { return search().whole(name); }
inline double decimal(const char* name) { return search().decimal(name); }
inline bool flag(const char* name) { return search().flag(name); }
inline std::string text(const char* name) { return search().text(name); }
}

// ---- help ------------------------------------------------------------------------------------

// program: the name of the program, from identity::PROGRAM.
inline std::string helpText(const std::string& program) {
    std::string s =
        program + " search   --v V --k K --t T --target B --lowest-target N --dir FOLDER [options]\n" +
        program + " profile  --pv V+1 --k K --t T --parent FILE --lowest-target N [options]\n" +
        program + " selftest [options]\n" +
        program + " bench    [options]   speed test in swaps per second, no covering is possible: C(64,16,3) with 83 blocks, below its proven\n"
        "                    lower bound 84. Two starts of 30 seconds each: random, and the 84 planes of AG(3,4) without one (480 uncovered)\n" +
        program + " help     (also --help or -h): this text\n" +
        program + " --version   the name and the version\n" +
        "\nWhole numbers have digits only. Decimal numbers may have a point and an exponent. A switch is 0 or 1.\n"
        "Every option may be given once, except --child and --parent of search.\n";
    std::string command, refused;
    for (const OptionRow& r : OPTION_TABLE) {
        if (*r.refused) { refused += std::string("  --") + r.name + "   " + r.refused + "\n"; continue; }
        if (command != r.command) s += "\noptions of " + (command = r.command) + "\n";
        s += std::string("  --") + r.name + " " + (r.kind == Kind::choice ? r.low : kindName(r.kind)) + "   " + r.meaning + ".";
        if (r.required) s += " Required.";
        if (r.repeat) s += " Repeatable.";
        if (*r.def) s += std::string(" Default ") + r.def + (*r.defSa ? std::string(", with --algo sa ") + r.defSa : "") + ".";
        if (*r.high) s += std::string(" Range ") + r.low + " to " + r.high + ".";
        if (*r.algo) s += std::string(" Only for --algo ") + r.algo + ".";
        s += "\n";
    }
    if (!refused.empty()) s += "\nrefused options\n" + refused;
    s += "\nthe live screen (search and bench on a terminal; --screen plain gives plain lines instead)\n"
         "  best covering     the smallest covering of this run and its file, in green\n"
         "  fewest uncovered  the fewest uncovered sets at the smallest number of blocks tried by any worker in this session,\n"
         "                    and when it was reached. Since the start of the session, not since the last restart\n"
         "  trend             the fewest uncovered sets now, one sign per second; min and max are its lowest and highest sign\n"
         "  worker rows       rule: the weight rule (below); size: blocks now; uncovered: sets not covered now; fewest: the fewest\n"
         "                    uncovered sets of this worker since the start of the session, at the smallest size of the session,\n"
         "                    written \"3 @32\": 3 sets at 32 blocks; not since its last restart. covering: its smallest covering;\n"
         "                    swaps/s: its moves per second over the last 10 seconds (steps/s in annealing); restarts: new starts.\n"
         "                    * and cyan: the best worker, by covering, else by fewest uncovered\n"
         "  rules             cN: weights on the uncovered sets, at most N, raised only when no move improves (c8 by default);\n"
         "                    u1: the same without a cap; u0: without a cap, raised after every move; nw: no weights;\n"
         "                    fE, gE: like u1 and u0, with older raises forgotten at the rate E; sa: simulated annealing\n"
         "  The screen never shows a probability or an expected time to success. After it, a short summary is printed;\n"
         "  the complete result is in log.jsonl, and is printed as a JSON line with --screen plain, into a file or into a pipe.\n"
         "  On a terminal a search that reaches its target ends with the file and the commands of the two verifiers.\n"
         "\nhistory.tsv (every search, also with --screen plain): one row per worker every second in the first minute, then every\n"
         "  10 seconds: time, worker, size, uncovered, fewest, fewest_size, steps, restarts. At most 64 MiB. A resume appends to it.\n"
         "  tools/report.py turns one or more run folders into a Markdown report, or with --html into one HTML file.\n";
    return s + "\nexit status: 0 target reached, 3 stopped without reaching it, 4 a covering below --lowest-target was found and kept, 1 error";
}
