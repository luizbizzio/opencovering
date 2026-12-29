// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Luiz Bizzio
// Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
// Search worker (weighted local search / annealing), the configuration of a search, the log, and saving and loading of a worker.
// The table of the options is in options.hpp, the format of the checkpoints in checkpoint.hpp.
#pragma once
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <csignal>
#include <ctime>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include "cover_state.hpp"
#include "repair.hpp"
#include "exact.hpp"
#include "identity.hpp"
#include "live.hpp"
#include "options.hpp"
#include "saving.hpp"
#include "trace.hpp"
#ifdef _WIN32
#include <psapi.h>
#else
#include <sys/resource.h>
#endif

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
static std::atomic<bool> gStop{false};
#ifdef COVSEARCH_PROFILE   // phase 3: section timers for wlsMove, read with __rdtsc; off in normal builds
#include <intrin.h>
struct Prof { u64 t[6] = {}, n = 0, cand = 0, around = 0, unc = 0, r[5] = {}, covers = 0; };  // r: rebuild, drift, drop, check, fresh
#define PROF_R(i, stmt) { u64 _a = __rdtsc(); stmt; gProf.r[i] += __rdtsc() - _a; }
static thread_local Prof gProf;
#define PROF_T(i) u64 _pt##i = __rdtsc()
#define PROF_ADD(i, a, b) gProf.t[i] += _pt##b - _pt##a
#else
#define PROF_T(i)
#define PROF_ADD(i, a, b)
#define PROF_R(i, stmt) { stmt; }
#endif
// Why all workers were told to stop. The first cause counts.
enum class Cause : int { none, signal, target, error, below };
static std::atomic<int> gCause{0};
static void stopAll(Cause c) {
    int none = 0;
    gCause.compare_exchange_strong(none, (int)c);
    gStop = true;
}
static void onSignal(int) { stopAll(Cause::signal); }

static std::string utcNow() {
    std::time_t t = std::time(nullptr);
    char buf[32];
    std::tm tm{};  // v3: std::gmtime returns shared static storage on some platforms and workers call this concurrently
#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    std::strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}
static std::string jsonStr(const std::string& text) {   // always valid UTF-8 (N1-28)
    const std::string s = validUtf8(text);
    std::string r = "\"";
    for (char c : s) { if (c == '"' || c == '\\') r += '\\'; r += (unsigned char)c < 32 ? ' ' : c; }
    return r + "\"";
}
// Shortest text that reads back to the same number. JSON has no infinity and no "not a number": they become texts.
static std::string jsonNumber(double x) {
    char buf[40];
    const auto r = std::to_chars(buf, buf + sizeof buf, x);
    const std::string s(buf, r.ptr);
    return std::isfinite(x) ? s : jsonStr(s);
}
static std::string jsonList(const std::vector<std::string>& v, bool texts) {
    std::string r = "[";
    for (size_t i = 0; i < v.size(); ++i) r += (i ? "," : "") + (texts ? jsonStr(v[i]) : v[i]);
    return r + "]";
}
static double peakMiB() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS m;
    if (GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof m)) return m.PeakWorkingSetSize / 1048576.0;
#elif defined(__linux__)
    rusage u{};
    if (getrusage(RUSAGE_SELF, &u) == 0) return u.ru_maxrss / 1024.0;      // Linux: kibibytes
#endif
    return 0;
}

struct InputFile { std::string option, path; u64 bytes; std::string sha256; };   // hash of the content that was read

// The first values are the defaults of the command line, from the table in options.hpp (N1-25).
struct Config {
    int v = 0, k = 0, t = (int)defaults::whole("t"), target = 0, start = 0;      // start 0: not given
    int lowestTarget = 0;   // the smallest number of blocks that the author allows (N1-31). 0: no limit, only inside tests
    std::string algo = defaults::text("algo"), init = "child", dir;
    std::vector<Cover> children, parents;
    std::vector<InputFile> inputs;
    u64 seed = (u64)defaults::whole("seed"), maxSteps = (u64)defaults::whole("max-steps"), stall = (u64)defaults::whole("stall"), audit = (u64)defaults::whole("audit");
    double seconds = defaults::decimal("seconds"), ckptSeconds = defaults::decimal("checkpoint"), reportSeconds = defaults::decimal("report");
    std::string priority = defaults::text("priority");      // only a record: main.cpp sets it
    std::string screen = defaults::text("screen");          // auto, live or plain: only the output of main.cpp. The moves do not depend on it
    int threads = (int)defaults::whole("threads"), tenure = (int)defaults::whole("tenure"), kick = (int)defaults::whole("kick"), pool = (int)defaults::whole("pool"), wcap = (int)defaults::whole("wcap");
    bool weights = defaults::flag("weights"), localMin = defaults::flag("local-min"), resume = defaults::flag("resume"), race = defaults::flag("race");
    double noise = defaults::decimal("noise"), t0 = defaults::decimal("t0"), t1 = defaults::decimal("t1"), reinit = defaults::decimal("reinit"), redrop = defaults::decimal("redrop");
    u64 drift = (u64)defaults::whole("drift");
    int exactR = (int)defaults::whole("exact-r"), exactTries = (int)defaults::whole("exact-tries"), exactMaxUnc = (int)defaults::whole("exact-max-unc"), shrinkTries = (int)defaults::whole("shrink-tries");
    u64 exactNodes = (u64)defaults::whole("exact-nodes");
    bool saveNear = true;
    // v3, all off by default
    bool aspire = defaults::flag("aspire");    // a tabu move is allowed if it completes the covering
    double elite = defaults::decimal("elite");       // share of re-drops that go back to the smallest covering of this worker
    bool mix = defaults::flag("mix");       // odd workers use uncapped weights raised after every move
    double freeze = defaults::decimal("freeze");      // keep seed blocks whose private share of C(k,t) is at least this
    int freezeStalls = (int)defaults::whole("freeze-stalls");  // release them after this many stalls without a new covering
    // phase 3, all off by default
    int keepWeights = (int)defaults::whole("keep-weights");    // H1: 0 reset weights at re-drops and restores, 1 keep them, 2 keep them halved
    bool dropWeighted = defaults::flag("drop-weighted");  // H2: drop the blocks of least private WEIGHT (equal to the count when weights are 1)
    bool tieAge = defaults::flag("tie-age");    // H3: among equal gains prefer the block with the oldest mark (timestamps, as in RWLS). Exact rule: docs/RESUME_AND_STOP.md, section 5
    u64 trace = (u64)defaults::whole("trace");              // stage 4: --trace N
    std::vector<Mask> planes;   // stage 4: --planes, label sets whose points are locked in any block that holds them whole
    int w0 = (int)defaults::whole("w0");             // stage 3, A1: initial weight of every cell (relative size of one weight increment = 1/w0)
    bool dropHard = defaults::flag("drop-hard");  // H4: drop the blocks with fewest "hard" private cells (no pair of the cell in another block)
    // stage 5, all off by default
    std::vector<std::string> portfolio;   // weight rule per worker, see Rule
    double forget = -1;                   // < 0: off
    u64 abandon = (u64)defaults::whole("abandon");                      // steps per attempt, 0: off
    double abandonGrow = defaults::decimal("abandon-grow");               // 0: off
    int abandonFloor = (int)defaults::whole("abandon-floor");
    bool levelWls2 = defaults::flag("level-wls2");
    // stage 6, all off by default
    int gainEval = 0;                     // 0 uncov (as stage 5), 1 pairs, 2 auto (needs OPT_EVAL and OPT_ULIST)
    i64 nwUntilUnc = -1;                  // >= 0: no weight raises until the uncovered count is <= this
    u64 nwUntilStall = (u64)defaults::whole("nw-until-stall");                 // > 0: ... or until this many steps without a new best
};

// stage 5: the weight rule of one worker.
struct Rule {
    bool weights = defaults::flag("weights"), localMin = defaults::flag("local-min");
    int wcap = (int)defaults::whole("wcap");
    double forget = -1;
    static Rule parse(const std::string& s) {
        Rule r;
        auto refuse = [&](const std::string& reason) { if (!reason.empty()) badValue("portfolio", s, reason); };
        if (s == "nw") { r.weights = false; return r; }
        if (s == "u1" || s == "u0") { r.wcap = 1 << 20; r.localMin = s == "u1"; return r; }
        if (s[0] == 'c') { int64_t x = 0; refuse(readWhole(s.substr(1), "4", "1048576", x)); r.wcap = (int)x; return r; }
        if (s[0] == 'f' || s[0] == 'g') { refuse(readDecimal(s.substr(1), "0", "0.5", r.forget)); r.wcap = 1 << 20; r.localMin = s[0] == 'f'; return r; }
        badValue("portfolio", s, "a rule is cN, u1, u0, nw, fE or gE");
    }
    // The rule of worker `id`. A later line overrides an earlier one.
    static Rule of(const Config& c, int id) {
        const bool free = c.mix && id % 2 == 1;
        Rule r;
        r.weights = c.weights; r.localMin = free ? false : c.localMin; r.wcap = free ? 1 << 20 : c.wcap;
        if (c.forget >= 0) { r.forget = c.forget; r.wcap = 1 << 20; }
        if (!c.portfolio.empty()) r = parse(c.portfolio[(size_t)id % c.portfolio.size()]);
        return r;
    }
};

#include "checkpoint.hpp"      // needs Config and Rule

struct Shared {
    std::mutex mu;
    std::atomic<int> bestBlocks{1 << 30};      // smallest covering that is reported. Written only by reported(); the main thread reads it at any time (N1-27)
    FILE* log = nullptr;
    Clock::time_point begin;
    double elapsed() const { return std::chrono::duration<double>(Clock::now() - begin).count(); }
    std::atomic<bool> logFailed{false};
    std::atomic<bool> below{false};       // a covering below --lowest-target was found and kept
    std::atomic<bool> withoutFile{false}; // a covering has no file, because no name could be used (N4-05-03)
    std::unique_ptr<live::Board> board;   // numbers for the live screen, one cache line per worker. Null: none (self-test)
    live::Notes notes;                    // messages of the workers: printed at once, or kept for the live screen
    void say(const std::string& line) { notes.say(elapsed(), line); }      // line: with its end of line
    // A failed write ends the search: the workers save their states and stop, and the program reports it (N1-10).
    void event(const std::string& json) {
        std::lock_guard<std::mutex> l(mu);
        if (log && (std::fprintf(log, "%s\n", json.c_str()) < 0 || std::fflush(log) != 0)) { logFailed = true; stopAll(Cause::error); }
    }
    // stage "start": before the search; "search": in a worker; "end": after it. worker and step are null if below 0.
    void error(const char* stage, int worker, i64 step, const std::string& message) {
        char buf[64];
        std::snprintf(buf, sizeof buf, "\"wall\":%.2f", elapsed());
        event("{\"event\":\"error\",\"utc\":\"" + utcNow() + "\"," + buf + ",\"stage\":\"" + stage + "\",\"worker\":" + (worker < 0 ? "null" : std::to_string(worker)) +
            ",\"step\":" + (step < 0 ? "null" : std::to_string(step)) + ",\"message\":" + jsonStr(message) + "}");
    }

    // ---- files of the run (N1-02). `mu` is never held while a file is written ----------------
    std::mutex covering;                  // one covering at a time; held by every writer of bestBlocks and keptBlocks
    int keptBlocks = 1 << 30;             // smallest covering with a file: also one at a stop, not reported yet. Protected by `covering`
    void reported(int blocks) {           // `covering` is held, or no worker runs yet
        bestBlocks = std::min(bestBlocks.load(), blocks);
        keptBlocks = std::min(keptBlocks, blocks);
    }
    struct Elsewhere { fs::path file; bool newest; std::string problem; };   // file: where the content is; empty: nowhere
    std::map<fs::path, Elsewhere> elsewhere;   // files whose last content is not under their name; protected by mu
    struct Kept { fs::path file; std::string problem; };

    // Saves a checkpoint or a near_ file, if necessary under another name. Returns where it is; empty if it could not be saved at all.
    // Both are states of the search: a later one replaces an earlier one with the same name. Coverings: keepCovering().
    // state: a checkpoint. It has a previous copy, and a file with another name may be replaced by a later state.
    Kept keep(const fs::path& p, const std::string& data, bool state, int worker, u64 step) {
        const Saved s = saveFile(p, data, state, RETRY_SECONDS);
        Kept k{s.done ? p : fs::path(), s.problem};
        std::error_code e;
        if (!s.done) for (const fs::path& q : otherNames(p)) {
            if (!state && fs::exists(q, e)) continue;
            if (saveFile(q, data, false, 0).done) { k.file = q; break; }
        }
        fs::path older;                   // from an earlier save of this run
        {
            std::lock_guard<std::mutex> l(mu);
            const auto x = elsewhere.find(p);
            if (x != elsewhere.end() && x->second.file != k.file) older = x->second.file;
            if (s.done) elsewhere.erase(p);
            else elsewhere[p] = {k.file.empty() ? older : k.file, !k.file.empty(), s.problem};
        }
        if (!s.problem.empty()) problem(s.done ? previousName(p) : p, s.done ? fs::path() : k.file, s.problem, worker, step);
        if (!k.file.empty() && !older.empty()) {
            const std::string why = saving::Patience{RETRY_SECONDS}([&] { std::error_code r; fs::remove(older, r); return r ? saving::reason("cannot remove the older file " + utf8(older), r) : ""; });
            if (!why.empty()) problem(older, k.file, why, worker, step);
        }
        return k;
    }
    // Saves a covering. No file is ever replaced or removed (N4-04-04). The names are <base>.txt, <base>_w<worker>.txt, <base>_w<worker>_2.txt
    // and so on, from number n on. A file with the same content is used. If a name cannot be used at all: .other, and an error at the end.
    static fs::path coveringName(const fs::path& folder, const std::string& base, int n, int worker) {
        return folder / (base + (n ? "_w" + std::to_string(worker) : "") + (n > 1 ? "_" + std::to_string(n) : "") + ".txt");
    }
    // The file that holds this covering under one of the names of this worker, from number n on. Empty: none, or it cannot be read.
    static fs::path fileOf(const fs::path& folder, const std::string& base, int n, const std::string& data, int worker) {
        for (;; ++n) {
            const fs::path p = coveringName(folder, base, n, worker);
            std::error_code e;
            if (!fs::exists(fs::symlink_status(p, e))) { if (n) return {}; continue; }      // the names after the first one are used in this order
            if (!saving::refuseLink(p).empty()) continue;
            bool same = false;
            saving::Patience{RETRY_SECONDS}([&]() -> std::string { try { same = readFile(p, utf8(p)) == data; return ""; } catch (const std::exception& x) { return errorText(x); } });
            if (same) return p;
        }
    }
    Kept keepCovering(const fs::path& folder, const std::string& base, int n, const std::string& data, int worker, u64 step) {
        if (const fs::path p = fileOf(folder, base, n, data, worker); !p.empty()) return {p, ""};
        fs::path wanted, p;
        std::string why;
        for (bool other = true; other; ++n) {
            p = coveringName(folder, base, n, worker);
            if (wanted.empty()) wanted = p;
            why = saveNew(p, data, RETRY_SECONDS, other);
        }
        if (why.empty()) {
            if (p != wanted) problem(wanted, p, "the name belongs to a file with another content, which stays as it is", worker, step);
            return {p, ""};
        }
        Kept k{fs::path(), why};
        for (const fs::path& q : otherNames(p)) {
            bool other;
            if (saveNew(q, data, 0, other).empty() && !other) { k.file = q; break; }
        }
        { std::lock_guard<std::mutex> l(mu); elsewhere[wanted] = {k.file, !k.file.empty(), why}; }
        problem(wanted, k.file, why, worker, step);
        return k;
    }
    void problem(const fs::path& file, const fs::path& savedAs, const std::string& why, int worker, u64 step) {
        char buf[96];
        std::snprintf(buf, sizeof buf, "\"wall\":%.2f,\"worker\":%d,\"step\":%llu", elapsed(), worker, (unsigned long long)step);
        event("{\"event\":\"save_problem\",\"utc\":\"" + utcNow() + "\"," + buf + ",\"file\":" + jsonStr(utf8(file.filename())) + ",\"saved_as\":" +
            (savedAs.empty() ? "null" : jsonStr(utf8(savedAs.filename()))) + ",\"message\":" + jsonStr(why) + "}");
    }
    // A file that is not a state and not a covering could not be written. The search goes on, and the run ends with an error.
    void notWritten(const fs::path& file, const std::string& why, int worker, u64 step) {
        { std::lock_guard<std::mutex> l(mu); elsewhere[file] = {fs::path(), false, why}; }
        problem(file, fs::path(), why, worker, step);
    }
    // "" if every file is under its name. Otherwise the text of the error that must end the run.
    std::string misplaced() {
        std::lock_guard<std::mutex> l(mu);
        std::string s;
        for (auto& [p, x] : elsewhere)
            s += (s.empty() ? "not every file of this run could be written under its name. " : " ") + utf8(p) + ": " +
                (x.newest ? "the content is in " + utf8(x.file) : x.file.empty() ? "the last content was not saved" : "the last content was not saved, an older one is in " + utf8(x.file)) + " (" + x.problem + ").";
        return s;
    }
};

// A covering below --lowest-target is in its file. It is read back and checked with the plain scan before it is reported.
// Returns the fields of the event, without the first ones.
static std::string checkedBelow(const fs::path& p, size_t blocks, int v, int k, int t, int lowest) {
    const std::string text = readFile(p, utf8(p));
    const Cover c = parseCover(text, utf8(p), v, k);
    if (c.size() != blocks || naiveUncovered(c, v, k, t) != 0) throw std::runtime_error("the covering below --lowest-target is wrong in its file " + utf8(p));
    return ",\"blocks\":" + std::to_string(blocks) + ",\"lowest_target\":" + std::to_string(lowest) + ",\"file\":" + jsonStr(utf8(p.filename())) + ",\"sha256\":\"" + identity::sha256(text) + "\"";
}

// A checked covering whose file cannot be written. Nothing of the state has changed yet, so the state still holds it (N4-05-01).
struct NoFile : std::runtime_error {
    Cover cover;
    NoFile(Cover c, const std::string& why) : std::runtime_error(why), cover(std::move(c)) {}
};

template <int T>
struct Worker {
    const Config& cfg;
    Shared& sh;
    int id;
    State<T> st;
    std::vector<std::unique_ptr<State<T>>> parentStates;
    Rng rng;
    // What a checkpoint holds: the list in checkpoint::Stored, filled by stored()
    u64 step = 0, accepted = 0, lastImprove = 0, restarts = 0, cycle = 0;
    double usedSeconds = 0;
    double solvedAt = -1;         // wall time at which this worker reached the target (not checkpointed)
    // Statistics of the whole run, checkpointed. A sample is the uncovered count before each move, in annealing before each group of
    // 1,024 proposals. It draws no random number (N1-32). `loaded` holds the values at the beginning of this session.
    u64 uncSum = 0, uncN = 0;
    struct Counters { u64 uncSum = 0, uncN = 0, pairEvals = 0, uncEvals = 0; } loaded;
    u32 sessions = 1;             // this one included (checkpointed)
    int groupLeft = 0;            // annealing: proposals left in the open group, and its temperature (checkpointed). Open only at a step limit
    float groupTemperature = 0;
    bool done = false;
    const char* stopReason = "";  // target, steps, time, signal, other_worker, error or below_lowest_target (not checkpointed)
    ExactRepair<T> ex;
    int wcap;                     // v3: per worker, see Config::mix
    bool localMin;
    bool useWeights = true;       // stage 5: per worker (Rule)
    double forgetEps = -1;        // stage 5: < 0 off
    double delta = 1;             // stage 5: current raise, grows by (1 + forgetEps) after every raise; checkpointed
    u64 rescales = 0, abandons = 0;   // stage 5 (rescales checkpointed; both reported)
    u64 attemptStart = 0;         // stage 5: step at which the current attempt began (checkpointed)
    i64 uRef = 0;                 // stage 5: uncovered count right after the drop that began it (checkpointed)
    bool nwPhase = false;         // stage 6: first phase without weight raises (checkpointed)
    u64 phaseSwitchStep = 0;      // stage 6: step at which it ended (checkpointed)
    u64 pairEvals = 0, uncEvals = 0;   // stage 6: how the gains were summed, in the whole run (checkpointed)
    std::vector<u8> eliteCover;   // v3: smallest covering of this worker, k bytes per block
    std::vector<Mask> frozenMasks;  // v3: sorted; blocks with these point sets are never changed or dropped
    std::vector<u64> frozen;      // the frozen block ids as bits (checkpointed). Not always all blocks with these point sets: see restore()
    int frozenCount = 0, frozenStalls = 0;
    FILE* traceF = nullptr;   // stage 4. Null: no --trace, or it could not be written
    fs::path traceName;
    double trG = 0, trL = 0, trM = 0, trU = 0; u64 trN = 0, trNeg = 0, trH0 = 0;   // stage 4: moves skipped because every block was locked
    int solved = 1 << 30;         // smallest complete covering this worker found
    int aim = 0;                  // size currently attempted
    std::vector<u8> lineage;      // last complete covering of the current descent, k bytes per block
    int best = 1 << 30;           // fewest uncovered at the current size
    int overallSize = 1 << 30;    // smallest size attempted so far, and the fewest uncovered seen there
    int overall = 1 << 30;
    int sessionSize = 1 << 30;    // the same for this session only, for the live screen. Not saved: a resume begins again. No move reads them
    int sessionFew = 1 << 30;
    std::vector<u8> bestPts;      // blocks of `best`, k bytes each
    std::vector<u64> tabu;        // stride per block: point may not re-enter before this step
    std::vector<float> negLog;    // -ln((i+0.5)/4096)

    static int capacity(const Config& c) {
        size_t m = std::max(c.start, c.target);
        for (auto& x : c.children) m = std::max(m, x.size());
        for (auto& x : c.parents) m = std::max(m, x.size());
        return (int)m + 1;
    }
    Worker(const Config& c, Shared& s, int id_)
        : cfg(c), sh(s), id(id_), st(c.v, c.k, capacity(c)), rng(c.seed * 1000003ull + (u64)id_ * 7919ull) {
        for (auto& p : c.parents) {
            parentStates.push_back(std::make_unique<State<T>>(c.v + 1, c.k, (int)p.size()));
            parentStates.back()->load(p);
        }
        st.w0 = c.w0;   // stage 3: every start goes through load() or rebuild(), which set the weights
        tabu.assign((size_t)st.cap * st.stride, 0);
        lockOn = !c.planes.empty(); lockv.assign(st.cap, Mask{});
        frozen.assign(st.words, 0);
        stamp.assign(st.cap, 0);
#ifdef OPT_EVAL
        mEval.assign((size_t)st.cap * MAXV, 0); MEval.assign(st.cap, 0); slotOf.assign(st.cap, 0);
#endif
        const Rule r = Rule::of(c, id_);
        useWeights = r.weights; wcap = r.wcap; localMin = r.localMin; forgetEps = r.forget;
        nwPhase = c.nwUntilUnc >= 0 || c.nwUntilStall > 0;   // stage 6
        negLog = checkpoint::acceptanceTable();
    }

    static fs::path stateName(const Config& c, int id) { return toPath(c.dir) / ("worker_" + std::to_string(id) + ".ckpt"); }
    fs::path ckptPath() const { return stateName(cfg, id); }

    // ---- starting points -------------------------------------------------------------------

    // Drop blocks until `size` remain, each time one of the `pool` blocks with fewest private cells.
    void dropTo(int size) {
        while (st.b > size) {
            std::vector<std::pair<i64, int>> p;
            for (int i = 0; i < st.b; ++i) if (!isFrozen(i)) {
                i64 s = cfg.dropWeighted ? privateWeight(i) : (i64)st.privateCount(i);
                if (cfg.dropHard) s += (i64)hardPrivate(i) << 32;   // H4: hard cells first, then the usual score
                p.push_back({s, i});
            }
            if (frozenCount && p.size() < 2) { unfreeze(); continue; }  // always leaves one block that may move
            std::sort(p.begin(), p.end());
            removeBlock(p[rng.below(std::min<u32>(cfg.pool, (u32)p.size()))].second);
        }
    }
    // H4: private cells of block i none of whose pairs lies in another block. After the drop of i such a cell can only
    // be covered again by a block that receives two of its points, which no single move does from the current blocks.
    int hardPrivate(int i) const {
        const u8* P = st.row(i);
        auto pairCount = [&](int a, int c) {
            const u64 *x = &st.inc[(size_t)a * st.words], *y = &st.inc[(size_t)c * st.words];
            int n = 0;
            for (int w = 0; w < st.words; ++w) n += popcnt(x[w] & y[w]);
            return n;
        };
        int pc[MAXK][MAXK];
        for (int a = 0; a < cfg.k; ++a) for (int c = a + 1; c < cfg.k; ++c) pc[a][c] = pairCount(P[a], P[c]);
        int n = 0;
        for (int a = 0; a < cfg.k; ++a) for (int c = a + 1; c < cfg.k; ++c) for (int d = c + 1; d < cfg.k; ++d) {
            if (T == 3 && st.cell[st.c3[P[d]] + st.c2[P[c]] + P[a]].cnt != 1) continue;
            if (pc[a][c] == 1 && pc[a][d] == 1 && pc[c][d] == 1) ++n;
        }
        return n;
    }
    i64 privateWeight(int i) const {  // H2: sum of the weights of the cells covered only by block i
        const i32* L = st.lossRow(i);
        const u8* P = st.row(i);
        i64 s = 0;
        for (int j = 0; j < cfg.k; ++j) s += L[P[j]];
        return s / T;
    }
    // ---- frozen blocks (v3) ----------------------------------------------------------------
    bool isFrozen(int i) const { return frozen[i >> 6] >> (i & 63) & 1; }
    void unfreeze() { frozenMasks.clear(); refreeze(); }
    void refreeze() {  // block ids change whenever the state is rebuilt; point sets of frozen blocks do not
        std::fill(frozen.begin(), frozen.end(), 0);
        frozenCount = 0;
        if (frozenMasks.empty()) return;
        for (int i = 0; i < st.b; ++i) if (std::binary_search(frozenMasks.begin(), frozenMasks.end(), st.mask[i])) {
            frozen[i >> 6] |= 1ull << (i & 63);
            ++frozenCount;
        }
    }
    void chooseFrozen() {
        frozenMasks.clear();
        frozenStalls = 0;
        if (cfg.freeze > 0) {
            double full = T == 3 ? st.c3[cfg.k] : st.c2[cfg.k];
            for (int i = 0; i < st.b; ++i) if (st.privateCount(i) >= cfg.freeze * full) frozenMasks.push_back(st.mask[i]);
            std::sort(frozenMasks.begin(), frozenMasks.end());
        }
        refreeze();
        if (frozenCount && st.b - frozenCount < 2) unfreeze();
    }
    // ---- stage 4: locked plane points ------------------------------------------------------
    std::vector<Mask> lockv;
    bool lockOn = false;
    void relock(int i) {
        Mask m{};
        const Mask& b = st.mask[i];
        for (const Mask& P : cfg.planes) if (!(P.w[0] & ~b.w[0]) && !(P.w[1] & ~b.w[1])) { m.w[0] |= P.w[0]; m.w[1] |= P.w[1]; }
        lockv[i] = m;
    }
    void relockAll() { if (lockOn) for (int i = 0; i < st.b; ++i) relock(i); }
    bool locked(int i, int o) const { return lockOn && lockv[i].has(o); }
    int unlockedOutside(int i, const u8* tr) const {   // movable points of block i that are not in the triple
        int n = 0;
        for (int a = 0; a < cfg.k; ++a) { int o = st.row(i)[a]; if (o != tr[0] && o != tr[1] && (T == 2 || o != tr[2]) && !locked(i, o)) ++n; }
        return n;
    }
    int looseBlock() {  // a random block that is not frozen; one draw when nothing is frozen
        if (frozenCount >= st.b) throw std::runtime_error("internal error: every block is frozen, so no block can be changed");      // N4-04-02
        int i;
        do i = (int)rng.below(st.b); while (isFrozen(i));
        return i;
    }
    void removeBlock(int i) {
        int l = st.b - 1;
        st.remove(i);
        bool fi = isFrozen(i), fl = isFrozen(l);
        frozenCount -= fi;
        frozen[l >> 6] &= ~(1ull << (l & 63));
        if (i != l) frozen[i >> 6] = (frozen[i >> 6] & ~(1ull << (i & 63))) | (u64)fl << (i & 63);
        if (lockOn && i != l) lockv[i] = lockv[l];
        if (i != l) std::copy(&tabu[(size_t)l * st.stride], &tabu[(size_t)l * st.stride] + st.stride, &tabu[(size_t)i * st.stride]);
        if (cfg.tieAge) { if (i != l) stamp[i] = stamp[l]; stamp[l] = 0; }
        std::fill(&tabu[(size_t)l * st.stride], &tabu[(size_t)l * st.stride] + st.stride, 0);
    }
    void addRandomTo(int size) {
        while (st.b < size) {
            Mask m;
            for (int n = 0; n < cfg.k;) { int p = (int)rng.below(cfg.v); if (!m.has(p)) { m.set(p); ++n; } }
            Block blk;
            for (int p = 0; p < cfg.v; ++p) if (m.has(p)) blk.push_back((u8)p);
            st.push(blk.data());
        }
    }
    // Move free seats (points whose removal uncovers nothing) at random; a covering stays a covering.
    void drift(u64 n) {
        for (u64 a = 0; a < n; ++a) {
            int i = (int)rng.below(st.b), o = st.row(i)[rng.below(cfg.k)], y = (int)rng.below(cfg.v);
            if (st.lossRow(i)[o] == 0 && !st.mask[i].has(y) && !isFrozen(i) && !locked(i, o)) { st.swapPoint(i, o, y); if (lockOn) relock(i); }
        }
    }
    // Back to the last covering of this descent: drift, then drop a block again.
    void resetDelta() { if (cfg.keepWeights == 0) delta = 1; else if (cfg.keepWeights == 2 && delta >= 2) delta *= 0.5; }
    // The search never begins a level below --target, whatever a file says (N4-04-03).
    void requireLevel() const {
        if (aim < cfg.target) throw std::runtime_error("internal error: the search would begin a level of " + std::to_string(aim) + " blocks, below --target " + std::to_string(cfg.target));
    }
    void beginAttempt() { attemptStart = step; uRef = (i64)st.unc.size(); }
    void redrop() {
        requireLevel();
        PROF_R(0, st.rebuild(lineage.data(), (int)(lineage.size() / cfg.k), cfg.keepWeights == 0));
        if (cfg.keepWeights == 2) st.halveWeights();
        resetDelta();
        if (cfg.tieAge) std::fill(stamp.begin(), stamp.end(), 0);
        refreeze();
        relockAll();
        std::fill(tabu.begin(), tabu.end(), 0);
        PROF_R(1, drift(cfg.drift));
        PROF_R(2, dropTo(aim));
        best = 1 << 30;
        noteBest();
        lastImprove = cycle = step;
        beginAttempt();
    }
    // stage 5, --level-wls2: the level change of wls2 v2. The covering stays, a block is dropped, and only the cells it
    // leaves uncovered go back to w0; the other weights and the tabu list are kept. No drift.
    void levelDrop() {
        requireLevel();
        dropTo(aim);
        st.resetUncoveredWeights();
        best = 1 << 30;
        noteBest();
        lastImprove = cycle = step;
        beginAttempt();
    }
    // stage 5, --abandon / --abandon-grow: give up the attempt, as wlsm2big does: back to the last covering, drop again.
    void abandonAttempt() {
        ++abandons;
        if (!lineage.empty()) redrop(); else freshStart();
    }
    void freshStart() {
        int size = 0;
        lineage.clear();
        std::string mode = cfg.init;
        if (mode == "random") {
            st.clear(true);
        } else if (mode == "child") {
            st.load(cfg.children[rng.below((u32)cfg.children.size())]);
        } else {  // pad | greedy | exact: delete a point of a covering on v+1 points
            State<T>& P = *parentStates[rng.below((u32)parentStates.size())];
            const int x = pointToDelete(P, rng);
            std::vector<std::pair<int, int>> cand;
            for (int i = 0; i < P.b; ++i) if (!P.mask[i].has(x)) cand.push_back({P.privateCount(i), i});
            std::sort(cand.begin(), cand.end());
            int A = cand[rng.below(std::min<u32>(cfg.pool, (u32)cand.size()))].second;
            Deletion<T> d(P, x, A);
            Fill f;
            if (mode != "pad") {
                FillProblem fp(d.coreMask, d.holes);
                f = fp.greedy(rng);
                if (mode == "exact") f = fp.exact(f, 20000);
            }
            st.load(applyDeletion(P, x, A, d, f, rng));
        }
        if (cfg.start) size = cfg.start;
        else size = mode == "child" ? st.b - 1 : st.b;  // a deletion has already dropped one block
        size = aim = std::max(size, cfg.target);
        std::fill(tabu.begin(), tabu.end(), 0);
        if (cfg.tieAge) std::fill(stamp.begin(), stamp.end(), 0);      // no block of an earlier attempt is left (N1-13)
        chooseFrozen();
        dropTo(size);
        addRandomTo(size);
        relockAll();
        delta = 1;
        best = 1 << 30;
        noteBest();
        lastImprove = cycle = step;
        beginAttempt();
    }
    void restoreBest() {
        st.rebuild(bestPts.data(), (int)(bestPts.size() / cfg.k), cfg.keepWeights == 0);
        if (cfg.keepWeights == 2) st.halveWeights();
        resetDelta();
        if (cfg.tieAge) std::fill(stamp.begin(), stamp.end(), 0);
        refreeze();
        // Without a free block the next kick or move would look for one for ever (N4-04-02). Annealing without a kick never asks for one:
        // such a run goes on without a move until the next restart, and nothing changes that.
        if (frozenCount == st.b && (cfg.kick > 0 || cfg.algo != "sa")) unfreeze();
        relockAll();
        std::fill(tabu.begin(), tabu.end(), 0);
    }
    void kickBlocks(int n) {
        for (int a = 0; a < n; ++a) {
            int i = looseBlock();
            for (int c = 0; c < cfg.k / 2; ++c) {
                int out = st.row(i)[rng.below(cfg.k)], in = (int)rng.below(cfg.v);
                if (!st.mask[i].has(in) && !locked(i, out)) { st.swapPoint(i, out, in); if (lockOn) relock(i); }
            }
        }
    }
    // The numbers of the live screen (docs/TERMINAL_SCREEN.md, section 4): relaxed stores into the cache line of this worker. No lock, no
    // random number, nothing that the moves read. Called where the worker reads the clock anyway, and at the beginning and end of a session.
    void publish() {
        if (!sh.board || id >= sh.board->n) return;
        live::Worker& p = sh.board->w[id];
        const auto put = [](std::atomic<uint64_t>& a, uint64_t x) { a.store(x, std::memory_order_relaxed); };
        put(p.steps, step); put(p.size, (uint64_t)st.b); put(p.uncovered, st.unc.size()); put(p.best, (uint64_t)best);
        put(p.covering, (uint64_t)solved); put(p.smallestSize, (uint64_t)sessionSize); put(p.fewestThere, (uint64_t)sessionFew); put(p.restarts, restarts);
    }
    void noteBest() {
        int u = (int)st.unc.size();
        if (aim < sessionSize) { sessionSize = aim; sessionFew = u; }      // fewest since the start of the session, at its smallest size; also below `best`
        else if (aim == sessionSize && u < sessionFew) sessionFew = u;
        if (u >= best) return;
        best = u;
        if (aim < overallSize) { overallSize = aim; overall = u; }
        else if (aim == overallSize) overall = std::min(overall, u);
        lastImprove = step;
        bestPts.resize((size_t)st.b * cfg.k);
        for (int i = 0; i < st.b; ++i) std::memcpy(&bestPts[(size_t)i * cfg.k], st.row(i), cfg.k);
    }

    // ---- weighted local search: one move ---------------------------------------------------

    struct Around { Mask others; int p, q; i32 w; };
    std::vector<Around> around[3];
    std::vector<std::pair<int, int>> loose;   // (block, incoming point), used when everything is tabu
    std::vector<u64> stamp;                   // H3: mark of each block: step of its last ordinary move. Not of an overwrite in wlsMove(), a drift or a kick
#ifdef OPT_EVAL
    static constexpr int MAXW = 1024;          // incidence words: blocks up to 65535
    std::vector<i32> mEval, slotOf;            // O2: m1 rows of the evaluated blocks, and each block's row
    std::vector<i64> MEval;
#endif

    void wlsMove() {
        PROF_T(0);
        auto& unc = st.unc;
        u32 r = unc[rng.below((u32)unc.size())];
        if (rng.next() >= (u64)(cfg.noise * 18446744073709549568.0))
            for (int s = 0; s < 3; ++s) { u32 r2 = unc[rng.below((u32)unc.size())]; if (st.cell[r2].w > st.cell[r].w) r = r2; }
        const u8* tr = &st.tp[(size_t)r * 4];

        for (int j = 0; j < T; ++j) around[j].clear();
        i64 all = 0;  // v3: a move of gain `all` covers everything and loses nothing
#ifdef OPT_ULIST
        // phase 3, O1: only the uncovered cells through each point of r, from the per-point lists. The entries of
        // around[j] are the same as below, in another order; they are only summed, so the move is the same.
        if (cfg.aspire) for (u32 u : unc) all += st.cell[u].w;
        // stage 6: built per point, and only when the gains are summed from it (always with --gain-eval uncov)
        auto buildAround = [&](int j) { for (u32 u : st.ulist[tr[j]]) {
            const u8* x = &st.tp[(size_t)u * 4];
            int a = 0;
            while (x[a] != tr[j]) ++a;
            Around e{Mask{}, 0, 0, st.cell[u].w};
            e.p = x[a == 0 ? 1 : 0];
            e.others.set(e.p);
            if constexpr (T == 3) { e.q = x[a == 2 ? 1 : 2]; e.others.set(e.q); }
            around[j].push_back(e);
        } };
        if (cfg.gainEval == 0) for (int j = 0; j < T; ++j) buildAround(j);
#else
        for (u32 u : unc) {
            all += st.cell[u].w;
            const u8* x = &st.tp[(size_t)u * 4];
            for (int j = 0; j < T; ++j) for (int a = 0; a < T; ++a) if (x[a] == tr[j]) {
                Around e{Mask{}, 0, 0, st.cell[u].w};
                e.p = x[a == 0 ? 1 : 0];
                e.others.set(e.p);
                if constexpr (T == 3) { e.q = x[a == 2 ? 1 : 2]; e.others.set(e.q); }
                around[j].push_back(e);
            }
        }
#endif

        PROF_T(1);
        i64 bg = INT64_MIN;
        int bi = -1, bout = -1, bin = -1;
        u32 ties = 0;
        u64 bstamp = 0;   // H3
        loose.clear();
#ifndef OPT_EVAL
        i32 m1[MAXV];      // OPT_EVAL takes the sums from mEval
#endif
        for (int j = 0; j < T; ++j) {
            int y = tr[j], p = tr[j == 0 ? 1 : 0], q = T == 3 ? tr[j == 2 ? 1 : 2] : p;
            const u64 *ip = &st.inc[(size_t)p * st.words], *iq = &st.inc[(size_t)q * st.words], *iy = &st.inc[(size_t)y * st.words];
#ifdef OPT_EVAL
            // phase 3, O2: the sums M and m1 of every evaluated block at once. For each uncovered cell through y, the
            // evaluated blocks that hold its two other points are an AND of incidence bitsets. Same numbers as the
            // per-block loop, and the loop below visits the blocks and points in the same order, so the random draws
            // for ties are the same.
            u64 ev[MAXW];
            int nev = 0;
            for (int wi = 0; wi < st.words; ++wi) {
                ev[wi] = 0;
                for (u64 bits = ip[wi] & iq[wi] & ~iy[wi] & ~frozen[wi]; bits; bits &= bits - 1) {
                    int i = wi * 64 + ctz(bits);
                    if (tabu[(size_t)i * st.stride + y] > step && !cfg.aspire) continue;
                    ev[wi] |= 1ull << (i & 63);
                    slotOf[i] = nev;
                    i32* mm = &mEval[(size_t)nev * MAXV];
                    const u8* P = st.row(i);
                    for (int a = 0; a < cfg.k; ++a) mm[P[a]] = 0;
                    MEval[nev++] = 0;
                }
            }
            bool usePairs = false;   // stage 6
#ifdef OPT_ULIST
            if constexpr (T == 3) {
                if (cfg.gainEval == 1) usePairs = true;
                else if (cfg.gainEval == 2) usePairs = (u64)nev * (u64)(cfg.k * (cfg.k - 1) / 2) < (u64)st.ulist[y].size() * (u64)st.words;
            }
            if (cfg.gainEval != 0 && !usePairs) buildAround(j);
            if (usePairs) {
                // the uncovered cells {y, a, b} with a, b in the block: the same cells as through around[j], so the
                // same integer sums M and m1; the selection loop below is unchanged
                ++pairEvals;
                for (int wi = 0; wi < st.words; ++wi) for (u64 bits = ev[wi]; bits; bits &= bits - 1) {
                    int i = wi * 64 + ctz(bits), s = slotOf[i];
                    const u8* P = st.row(i);
                    i32* mm = &mEval[(size_t)s * MAXV];
                    for (int a = 0; a < cfg.k; ++a) for (int c = a + 1; c < cfg.k; ++c) {
                        int x1 = P[a], x2 = P[c];
                        u32 r = y < x1 ? st.c3[x2] + st.c2[x1] + (u32)y : y < x2 ? st.c3[x2] + st.c2[y] + (u32)x1 : st.c3[y] + st.c2[x2] + (u32)x1;
                        if (st.cell[r].cnt) continue;
                        const i32 cw = st.cell[r].w;
                        MEval[s] += cw; mm[x1] += cw; mm[x2] += cw;
                    }
                }
            } else ++uncEvals;
#endif
            if (nev && !usePairs) for (const Around& e : around[j]) {
                const u64* ia = &st.inc[(size_t)e.p * st.words];
                const u64* ib = &st.inc[(size_t)(T == 3 ? e.q : e.p) * st.words];
                for (int wi = 0; wi < st.words; ++wi) for (u64 bits = ev[wi] & ia[wi] & ib[wi]; bits; bits &= bits - 1) {
                    int s = slotOf[wi * 64 + ctz(bits)];
                    MEval[s] += e.w;
                    i32* mm = &mEval[(size_t)s * MAXV];
                    mm[e.p] += e.w;
                    if constexpr (T == 3) mm[e.q] += e.w;
                }
            }
#endif
            for (int wi = 0; wi < st.words; ++wi) for (u64 bits = ip[wi] & iq[wi] & ~iy[wi] & ~frozen[wi]; bits; bits &= bits - 1) {
                int i = wi * 64 + ctz(bits);
                loose.push_back({i, y});
                bool held = tabu[(size_t)i * st.stride + y] > step;
                if (held && !cfg.aspire) continue;
                const u8* P = st.row(i);
                const i32* L = st.lossRow(i);
#ifdef OPT_EVAL
                const i64 M = MEval[slotOf[i]];
                const i32* m1 = &mEval[(size_t)slotOf[i] * MAXV];
#ifdef OPT_PRUNE
                // phase 3, O3: every move of this block has gain M - m1[o] - L[o] <= M, as m1 and L are sums of
                // positive weights. If M < bg no move here can win or tie, and the loop below would draw nothing.
                if (M < bg) continue;
#endif
#else
                for (int a = 0; a < cfg.k; ++a) m1[P[a]] = 0;
                i64 M = 0;
                const Mask& bm = st.mask[i];
                for (const Around& e : around[j]) {
                    if ((e.others.w[0] & ~bm.w[0]) | (e.others.w[1] & ~bm.w[1])) continue;
                    M += e.w;
                    m1[e.p] += e.w;
                    if constexpr (T == 3) m1[e.q] += e.w;
                }
#endif
                for (int a = 0; a < cfg.k; ++a) {
                    int o = P[a];
                    if (o == p || o == q) continue;
                    if (locked(i, o)) continue;   // stage 4
                    i64 g = M - m1[o] - L[o];
                    if (held && g != all) continue;
                    if (cfg.tieAge) {   // H3: (gain, then older block) decides; equal stamps are drawn as before
                        if (g > bg || (g == bg && stamp[i] < bstamp)) { bg = g; bi = i; bout = o; bin = y; ties = 1; bstamp = stamp[i]; }
                        else if (g == bg && stamp[i] == bstamp && rng.below(++ties) == 0) { bi = i; bout = o; bin = y; }
                        continue;
                    }
                    if (g > bg) { bg = g; bi = i; bout = o; bin = y; ties = 1; }
                    else if (g == bg && rng.below(++ties) == 0) { bi = i; bout = o; bin = y; }
                }
            }
        }
        if (bi < 0) {
            if (lockOn) {   // stage 4: only candidates and blocks that still have a movable point
                std::vector<std::pair<int, int>> keep;
                for (auto& e : loose) if (unlockedOutside(e.first, tr)) keep.push_back(e);
                loose.swap(keep);
            }
            if (loose.empty() || cfg.k <= T - 1) {  // no block holds T-1 of the points: overwrite one
                bi = looseBlock();
                if (lockOn) {
                    int need = 0;
                    for (int j = 0; j < T; ++j) need += !st.mask[bi].has(tr[j]);
                    for (int a = 0; a < 64 && unlockedOutside(bi, tr) < need; ++a) bi = looseBlock();
                    if (unlockedOutside(bi, tr) < need) return;   // every block is locked: skip the move
                }
                for (int j = 0; j < T; ++j) if (!st.mask[bi].has(tr[j])) {
                    int o;
                    if (lockOn && !unlockedOutside(bi, tr)) return;   // a swap above completed a plane
                    do o = st.row(bi)[rng.below(cfg.k)]; while (o == tr[0] || o == tr[1] || (T == 3 && o == tr[2]) || locked(bi, o));
                    st.swapPoint(bi, o, tr[j]);
                    if (lockOn) relock(bi);
                }
                return;
            }
            auto [i, y] = loose[rng.below((u32)loose.size())];
            bi = i; bin = y;
            do bout = st.row(bi)[rng.below(cfg.k)]; while (bout == tr[0] || bout == tr[1] || (T == 3 && bout == tr[2]) || locked(bi, bout));
        }
        PROF_T(2);
        if (cfg.trace) {
            i64 L = st.lossRow(bi)[bout]; trL += (double)L; trU += (double)st.unc.size(); ++trN;
            if (bg != INT64_MIN) { trG += (double)bg; trM += (double)(bg + L); trNeg += bg <= 0; }
        }
        st.swapPoint(bi, bout, bin);
        if (lockOn) relock(bi);
        if (cfg.tieAge) stamp[bi] = step;
        PROF_T(3);
        ++accepted;
        tabu[(size_t)bi * st.stride + bout] = step + cfg.tenure + rng.below(4);
        if (useWeights && !nwPhase && !(localMin && bg > 0)) {
            i32 top = 0;
            if (forgetEps < 0) {
                for (u32 u : st.unc) top = std::max(top, st.bump(u));
                if (top >= wcap) st.halveWeights();
            } else {
                // stage 5, forgetting: raises grow geometrically, so a raise made n raises ago weighs (1+eps)^-n of the
                // current one. Halving every weight together with the raise keeps the ratios (up to rounding).
                const i32 inc = std::max<i32>(1, (i32)(delta + 0.5));
                for (u32 u : st.unc) top = std::max(top, st.bumpBy(u, inc));
                delta *= 1 + forgetEps;
                if (top >= wcap || delta >= 4096) { st.halveWeights(); if (delta >= 2) delta *= 0.5; ++rescales; }
            }
        }
        PROF_T(4);
#ifdef COVSEARCH_PROFILE
        PROF_ADD(0, 0, 1); PROF_ADD(1, 1, 2); PROF_ADD(2, 2, 3); PROF_ADD(3, 3, 4);
        ++gProf.n; gProf.cand += loose.size(); gProf.unc += st.unc.size();
        for (int j = 0; j < T; ++j) gProf.around += around[j].size();
#endif
    }

    // ---- simulated annealing on the plain uncovered count ----------------------------------

    // The next proposals of the open group, or of a new one, but none beyond the step limit. So a run ends exactly at its limit, and a
    // resume goes on with the rest of the group at the same temperature (N1-08).
    void anneal() {
        if (!groupLeft) {
            groupLeft = checkpoint::GROUP;
            groupTemperature = checkpoint::temperature(cfg, step - cycle);
            uncSum += st.unc.size(); ++uncN;
        }
        const int n = cfg.maxSteps ? (int)std::min<u64>((u64)groupLeft, cfg.maxSteps - step) : groupLeft;
        saBatch(n, groupTemperature);
        groupLeft = st.unc.empty() ? 0 : groupLeft - n;      // a covering ends its group
        if (!groupLeft) groupTemperature = 0;
    }
    void saBatch(int n) { saBatch(n, checkpoint::temperature(cfg, step - cycle)); }
    void saBatch(int n, float temp) {  // n proposals at one temperature
        const int k = cfg.k, v = cfg.v;
        for (int a = 0; a < n; ++a) {
            u64 r = rng.next();
            int i = (int)(((r & 0xffff) * (u64)st.b) >> 16);
            if (isFrozen(i)) { ++step; continue; }
            int o = st.row(i)[((r >> 16 & 0xffff) * k) >> 16];
            int y = (int)(((r >> 32 & 0xffff) * v) >> 16);
            ++step;
            const Mask& bm = st.mask[i];
            if (bm.has(y)) continue;
            float thr = temp * negLog[r >> 52];
            int d = st.lossRow(i)[o];
            if (d - st.ucnt[y] > thr) continue;  // cannot be accepted whatever the gain
            if (st.ucnt[y]) {
                Mask m = bm;
                m.clear(o); m.set(y);
                for (u32 u : st.unc) {
                    const u8* x = &st.tp[(size_t)u * 4];
                    bool has = x[0] == y || x[1] == y || (T == 3 && x[2] == y);
                    if (has && m.has(x[0]) && m.has(x[1]) && (T == 2 || m.has(x[2]))) --d;
                }
                if (d > thr) continue;
            }
            st.swapPoint(i, o, y);
            ++accepted;
            if ((int)st.unc.size() < best) { noteBest(); if (st.unc.empty()) return; }
        }
    }

    // ---- driver ----------------------------------------------------------------------------

    // ---- trace (N1-08) ---------------------------------------------------------------------
    // Every session has its own new file, made before the search (trace.hpp). A trace has no effect on the search. If a line cannot be
    // written, the search goes on without the trace, the log says so, and the run ends with an error.
    void takeTrace(TraceFile t) {      // the log names the file
        if (!t.f) return;
        traceF = t.f;
        traceName = std::move(t.name);
        char buf[128];
        std::snprintf(buf, sizeof buf, "\"worker\":%d,\"wall\":%.2f,\"step\":%llu,\"session\":%u", id, sh.elapsed(), (unsigned long long)step, sessions);
        sh.event("{\"event\":\"trace_file\",\"utc\":\"" + utcNow() + "\"," + buf + ",\"file\":" + jsonStr(utf8(traceName.filename())) + "}");
    }
    // Can this session make a move? Not at the limit of steps, and not with a covering that reaches the target.
    bool canMove() const { return !(cfg.maxSteps && step >= cfg.maxSteps) && !(st.unc.empty() && (int)present().size() <= cfg.target); }
    void noTrace(const std::string& why) {
        if (traceF) std::fclose(traceF);
        traceF = nullptr;
        sh.notWritten(traceName, why, id, step);
    }
    void traceLine() {
        if (!traceF) return;
        i64 wm = 0; double ws = 0;
        for (u32 u : st.unc) { wm = std::max<i64>(wm, st.cell[u].w); ws += st.cell[u].w; }
        double aw = 0; for (size_t c = 0; c < st.ncells; ++c) aw += st.cell[c].w;
        double n = trN ? (double)trN : 1;
        std::fprintf(traceF, "%llu,%d,%zu,%lld,%.3f,%.3f,%llu,%.3f,%.3f,%.3f,%.4f,%llu\n", (unsigned long long)step, st.b, st.unc.size(), (long long)wm,
            st.unc.empty() ? 0.0 : ws / st.unc.size(), aw / st.ncells, (unsigned long long)trN, trG / n, trM / n, trL / n, trNeg / n, (unsigned long long)(st.halvings - trH0));
        if (std::ferror(traceF)) { noTrace(saving::reason("cannot write all of " + utf8(traceName), saving::last())); return; }
        trG = trL = trM = trU = 0; trN = trNeg = 0; trH0 = st.halvings;
    }
    // Before every saved state, so that the file holds all lines up to its step. close: at the end of the session.
    void flushTrace(bool close) {
        if (!traceF) return;
        if (std::fflush(traceF) != 0 || std::ferror(traceF)) { noTrace(saving::reason("cannot write all of " + utf8(traceName), saving::last())); return; }
        if (!close) return;
        FILE* f = traceF;
        traceF = nullptr;
        if (std::fclose(f) != 0) noTrace(saving::reason("cannot write all of " + utf8(traceName), saving::last()));
    }

    void report(const char* what, const std::string& more = "") {   // more: further fields, with a comma before each
        char buf[600];
        std::snprintf(buf, sizeof buf,
            "{\"event\":\"%s\",\"utc\":\"%s\",\"worker\":%d,\"wall\":%.2f,\"size\":%d,\"uncovered\":%d,\"best\":%d,\"overall_best\":%d,\"steps\":%llu,\"accepted\":%llu,\"restarts\":%llu,\"smallest_cover\":%d,\"exact_tries\":%llu,\"exact_hits\":%llu,\"exact_filtered\":%llu,\"exact_aborted\":%llu,\"abandons\":%llu,\"rescales\":%llu}",
            what, utcNow().c_str(), id, sh.elapsed(), st.b, (int)st.unc.size(), best, overall, (unsigned long long)step,
            (unsigned long long)accepted, (unsigned long long)restarts, solved == 1 << 30 ? 0 : solved,
            (unsigned long long)ex.tries, (unsigned long long)ex.hits, (unsigned long long)ex.filtered, (unsigned long long)ex.aborted, (unsigned long long)abandons, (unsigned long long)rescales);
        std::string s = buf;
        s.insert(s.size() - 1, more);
        sh.event(s);
    }

    // The beginning of a message, as version 0.1.0 printed it: time, worker, a number of blocks.
    std::string line(const char* format, int blocks) const {
        char buf[200];
        std::snprintf(buf, sizeof buf, format, sh.elapsed(), id, blocks);
        return buf;
    }
    void pushBlock(const u8* P) { st.push(P); }
    // r blocks around the uncovered sets -> r new blocks (near-covering) or r -> r-1 (covering)
    bool exactTry(bool shrink) {
        if (cfg.exactR < 2) return false;
        int r = 2 + (int)rng.below(cfg.exactR - 1);
        int s = shrink ? r - 1 : r;
        return ex.attempt(st, r, s, cfg.exactNodes, rng, [&](int i) { removeBlock(i); }, [&](const u8* P) { pushBlock(P); });
    }
    bool exactShrink() {
        for (int a = 0; a < cfg.shrinkTries; ++a) {
            if (a && a % 50 == 0) drift(2000);
            if (exactTry(true)) return true;
        }
        return false;
    }
    bool exactRepairBest() {
        if (best > cfg.exactMaxUnc || bestPts.empty()) return false;
        restoreBest();
        for (int a = 0; a < cfg.exactTries; ++a) if (exactTry(false)) return true;
        return false;
    }

    Cover present() const {      // the blocks of the state, each one once, in rising order
        Cover c = st.blocks();
        std::sort(c.begin(), c.end());
        c.erase(std::unique(c.begin(), c.end()), c.end());
        return c;
    }
    static std::vector<u8> flat(const Cover& c) {
        std::vector<u8> rows;
        for (auto& blk : c) rows.insert(rows.end(), blk.begin(), blk.end());
        return rows;
    }
    // Is the complete covering of this state already reported? Then it is `lineage`. Otherwise it has at most `aim` blocks, and `lineage` is
    // empty or has aim + 1. Proof: section 4 of docs/RESUME_AND_STOP.md.
    bool reported() const { return st.unc.empty() && flat(present()) == lineage; }
    static void mustCover(const Cover& c, const Config& cfg) {      // the direct check
#ifdef OPT_FASTCHECK
        i64 missing; PROF_R(3, missing = bitsetUncovered(c, cfg.v, cfg.k, cfg.t));
#else
        i64 missing; PROF_R(3, missing = naiveUncovered(c, cfg.v, cfg.k, cfg.t));
#endif
        if (missing != 0) throw std::runtime_error("internal error: claimed covering fails the direct check");
    }

    // The order matters (N4-05-01, section 2.1 of docs/RESUME_AND_STOP.md): the file, then the state, then the event. If the file cannot be
    // written, the state is still "complete and not reported". Then the caller saves it as it is.
    void onCover() {
        const bool again = reported();      // only at the beginning of a resume: a run ends with the covering of its target (N1-18)
        const Cover c = present();
        mustCover(c, cfg);
        const int blocks = (int)c.size();
        const bool below = blocks < cfg.lowestTarget;
        std::string fields, saved = "null";      // saved: the name of the file written now (review of 1.0.0, S13)
        try {
            std::lock_guard<std::mutex> l(sh.covering);
            if (blocks < sh.bestBlocks || below) {      // bestBlocks is never above `solved`
                const fs::path file = keepCovering(c, blocks < sh.keptBlocks ? 0 : 1);      // below the limit, each worker keeps its covering
                if (below) fields = checkedBelow(file, c.size(), cfg.v, cfg.k, cfg.t, cfg.lowestTarget);      // N1-31: read back and checked
                sh.reported(blocks);      // only now (ASTRA-N1-04)
                saved = jsonStr(utf8(file.filename()));
                sh.say(line("[%9.2fs] worker %d: covering with %d blocks -> ", blocks) + utf8(file.filename()) + "\n");
            }
        } catch (const std::exception& e) { throw NoFile(c, errorText(e)); }
        const bool smaller = blocks < solved;
        solved = std::min(solved, blocks);
        aim = blocks - 1;
        lineage = flat(c);
        if (smaller) { eliteCover = lineage; frozenStalls = 0; }
        if (!again) report("cover", ",\"blocks_distinct\":" + std::to_string(blocks) + ",\"file\":" + saved);      // size: the state, which may hold a block twice
        if (below) {   // N1-31: now reported; then everything stops
            char buf[96];
            std::snprintf(buf, sizeof buf, "\"wall\":%.2f,\"worker\":%d,\"step\":%llu", sh.elapsed(), id, (unsigned long long)step);
            done = true; solvedAt = sh.elapsed(); stopReason = "below_lowest_target";
            sh.below = true;
            sh.event("{\"event\":\"below_lowest_target\",\"utc\":\"" + utcNow() + "\"," + buf + fields + "}");
            stopAll(Cause::below);
            return;
        }
        if (solved <= cfg.target) { done = true; solvedAt = sh.elapsed(); if (cfg.race) stopAll(Cause::target); return; }
        // phase 2: exact shrink removed from the main loop (campaign 1, A2: worse at equal time, overran the time limit)
        if (cfg.levelWls2) levelDrop(); else redrop();
    }

    // The search ends with a complete covering that is not reported: a signal, another worker or an error came between the two (N1-17).
    // The covering is checked and gets a file by the rule of onCover(). The state does not change, and no random number is drawn, so a
    // resume reports the covering as a run without a break does, if the checkpoints of all workers are there. state: where the state was saved just before.
    void coverAtStop(const Shared::Kept& state) {
        const Cover c = present();
        fs::path file;
        try {
            std::lock_guard<std::mutex> l(sh.covering);
            if ((int)c.size() < sh.bestBlocks) {      // a file of another worker with the same covering is enough
                if (file = fileOf(c); file.empty()) file = keepCovering(c, (int)c.size() < sh.keptBlocks ? 0 : 1);
                sh.keptBlocks = std::min(sh.keptBlocks, (int)c.size());
            }
        } catch (const std::exception& e) { throw std::runtime_error(errorText(e) + ". " + whereIsIt(c, state)); }
        report("cover_at_stop", ",\"blocks\":" + std::to_string(c.size()) + ",\"file\":" + (file.empty() ? "null" : jsonStr(utf8(file.filename()))));
        if (file.empty()) return;
        sh.say(line("[%9.2fs] worker %d: stopped with a covering of %d blocks, reported after a resume -> ", (int)c.size()) + utf8(file.filename()) + "\n");
    }

    // ---- a covering without a file (N4-05-01) --------------------------------------------------
    // Saves the state, reads it back, examines it as a resume does and compares its covering with `c`. If this fails, Kept names no file.
    Shared::Kept saveForSure(const Cover& c) const {
        Shared::Kept k;
        try {
            k = save();
            if (!k.file.empty()) {
                const checkpoint::Stored s = examined(readFile(k.file, utf8(k.file)), cfg, id);
                Cover there = checkpoint::coverOf(s.pts.data(), s.b, cfg.k, MAXK);
                std::sort(there.begin(), there.end());
                there.erase(std::unique(there.begin(), there.end()), there.end());
                if (!s.unc.empty() || there != c) throw std::runtime_error(utf8(k.file) + " was saved, but it holds another covering");
            }
        } catch (const std::exception& e) {
            k = {fs::path(), errorText(e)};
            sh.notWritten(ckptPath(), k.problem, id, step);      // so the run ends with an error also if the covering gets its file
        }
        return k;
    }
    // Two statements, never one (N4-05-03): the covering is in this file; a resume needs the checkpoints of all workers. first: what must be
    // done before a resume.
    static std::string preserved(const fs::path& file, const std::string& first) {
        return "The covering is preserved in " + utf8(file) + ". Keep this file, even if the run cannot be resumed. " + first +
            "--resume 1 writes the file of the covering only if the checkpoints of ALL workers are in the folder and valid";
    }
    // Where the covering is that has no file, for the text of the error. In the last case the text holds the covering itself.
    std::string whereIsIt(const Cover& c, const Shared::Kept& state) const {
        sh.withoutFile = true;
        if (state.file == ckptPath()) return preserved(state.file, "Then remove the cause: ");
        if (!state.file.empty()) return preserved(state.file, "The state of this worker has this other name, because its own could not be used. For a resume first give it the name " + utf8(ckptPath()) + " and remove the cause: ");
        std::string s = "The covering is in no file, because the state of this worker cannot be saved either (" + (state.problem.empty() ? "no folder" : state.problem) + "). Keep this text. Its blocks: ";
        for (size_t i = 0; i < c.size(); ++i) {
            if (i) s += "; ";
            for (size_t j = 0; j < c[i].size(); ++j) s += (j ? " " : "") + std::to_string(c[i][j] + 1);
        }
        return s + ". End of the blocks";
    }

    void onStall() {
        ++restarts;
        if (frozenCount && ++frozenStalls >= cfg.freezeStalls) unfreeze();
        // phase 2: exact repair on stall removed from the main loop (campaign 1, A2)
        double u = rng.below(1 << 20) / double(1 << 20);
        if (u < cfg.reinit) { PROF_R(4, freshStart()) }
        else if (!lineage.empty() && u < cfg.reinit + cfg.redrop) {
            if (cfg.elite > 0 && !eliteCover.empty() && rng.below(1 << 20) < cfg.elite * (1 << 20)) {
                lineage = eliteCover;
                aim = (int)(eliteCover.size() / cfg.k) - 1;
            }
            redrop();
        }
        else {
            restoreBest();
            kickBlocks(cfg.kick);
            lastImprove = cycle = step;
        }
    }

    void run(bool resumed) {
        if (!resumed) freshStart();
        double base = usedSeconds, nextCkpt = cfg.ckptSeconds, nextReport = cfg.reportSeconds;
        auto t0 = Clock::now();
        const bool sa = cfg.algo == "sa";
        const int batch = sa ? checkpoint::GROUP : 1;
        u64 sinceClock = 0;
        stopReason = "";
        auto cover = [&] {      // onCover(). If its file cannot be written, the state is saved as it is, and the worker ends with an error
            try { onCover(); }
            catch (const NoFile& e) {
                usedSeconds = base + std::chrono::duration<double>(Clock::now() - t0).count();
                std::string trace;
                try { flushTrace(true); } catch (const std::exception& x) { trace = ". Also: " + errorText(x); }      // the state comes first
                throw std::runtime_error(errorText(e) + ". " + whereIsIt(e.cover, saveForSure(e.cover)) + trace);
            }
        };
        // The look at the clock: the numbers of the screen, the time limit, a progress line and a checkpoint when they are due. false: the
        // time limit is reached. It draws no random number and changes no state of the search.
        auto lookAtClock = [&] {
            publish();
            double now = std::chrono::duration<double>(Clock::now() - t0).count();
            usedSeconds = base + now;
            if (cfg.seconds && now >= cfg.seconds) { stopReason = "time"; return false; }
            if (now >= nextReport) { report("progress"); nextReport = now + cfg.reportSeconds; }
            if (now >= nextCkpt) { flushTrace(false); save(); nextCkpt = now + cfg.ckptSeconds; }
            return true;
        };
        publish();
        while (!gStop && !done) {
            if (st.unc.empty()) {
#ifdef COVSEARCH_PROFILE
                ++gProf.covers;
#endif
                cover();
                // Also after each reported covering: a search can find covering after covering without a move, and then sinceClock does not
                // grow. A stop here can leave the next complete covering unreported, as a signal can: see coverAtStop() after the loop.
                if (!done && !gStop && !lookAtClock()) break;
                continue;
            }
            if (cfg.maxSteps && step >= cfg.maxSteps) { stopReason = "steps"; break; }
            if (sinceClock >= (sa ? 65536u : 256u)) {
                sinceClock = 0;
                if (!lookAtClock()) break;
            }
            sinceClock += batch;
            if (nwPhase && ((cfg.nwUntilUnc >= 0 && (i64)st.unc.size() <= cfg.nwUntilUnc) || (cfg.nwUntilStall && step - lastImprove >= cfg.nwUntilStall))) {
                nwPhase = false; phaseSwitchStep = step;   // stage 6
            }
            if (sa) anneal();
            else {
                ++step;
                uncSum += st.unc.size(); ++uncN;
                wlsMove();
                if (cfg.trace && step % cfg.trace == 0 && !cfg.dir.empty()) traceLine();
#ifdef COVSEARCH_PROFILE
                { u64 a = __rdtsc(); noteBest(); gProf.t[4] += __rdtsc() - a; }
#else
                noteBest();
#endif
            }
            if (!sa && !st.unc.empty() && ((cfg.abandon && step - attemptStart >= cfg.abandon) ||
                (cfg.abandonGrow > 0 && (double)st.unc.size() > cfg.abandonGrow * (double)std::max<i64>(uRef, cfg.abandonFloor)))) { abandonAttempt(); continue; }
            if (cfg.audit && step % cfg.audit < (u64)batch) st.audit();
            if (cfg.stall && !groupLeft && !st.unc.empty() && step - (sa ? cycle : lastImprove) >= cfg.stall) onStall();
        }
        publish();
        bool open = !done && st.unc.empty() && !reported();      // never at a limit of steps, which is tested after onCover(); possible at the time limit
        if (open) {
            const Cover c = present();
            if ((int)c.size() < cfg.lowestTarget) { cover(); open = false; }      // the same as in the loop: no search follows such a covering
            else mustCover(c, cfg);
        }
        if (!*stopReason) {
            const Cause cause = (Cause)gCause.load();
            stopReason = done ? "target" : cause == Cause::signal ? "signal" : cause == Cause::target ? "other_worker" : cause == Cause::below ? "below_lowest_target" : "error";
        }
        flushTrace(true);
        usedSeconds = base + std::chrono::duration<double>(Clock::now() - t0).count();
        const Shared::Kept state = open ? saveForSure(present()) : save();
        if (cfg.saveNear && !cfg.dir.empty() && !bestPts.empty() && best > 0 && best < (1 << 30)) {
            Cover c;
            for (size_t i = 0; i < bestPts.size(); i += cfg.k) c.emplace_back(&bestPts[i], &bestPts[i] + cfg.k);
            sh.keep(toPath(cfg.dir) / ("near_" + std::to_string(cfg.v) + "_" + std::to_string(cfg.k) + "_" + std::to_string(cfg.t) + "_" +
                std::to_string(c.size()) + "_w" + std::to_string(id) + "_u" + std::to_string(best) + ".txt"), coverText(c), false, id, step);
        }
        if (open) coverAtStop(state);      // after the state is saved: if the file fails, the saved state still holds the covering
        report("stop", ",\"requested_steps\":" + (cfg.maxSteps ? std::to_string(cfg.maxSteps) : "null") + ",\"stop_reason\":" + jsonStr(stopReason));
#ifdef COVSEARCH_PROFILE
        {
            u64 tot = 0; for (u64 x : gProf.t) tot += x;
            char b[900];
            std::snprintf(b, sizeof b, "{\"event\":\"profile\",\"worker\":%d,\"moves\":%llu,\"cycles_per_move\":%.0f,\"share_scan_unc\":%.3f,\"share_eval\":%.3f,\"share_swap\":%.3f,\"share_weights\":%.3f,\"share_notebest\":%.3f,\"mean_candidates\":%.2f,\"mean_around\":%.2f,\"mean_unc\":%.2f,\"halvings\":%llu,\"covers\":%llu,\"move_cycles\":%llu,\"restart_cycles\":{\"rebuild\":%llu,\"drift\":%llu,\"drop\":%llu,\"check\":%llu,\"fresh\":%llu}}",
                id, (unsigned long long)gProf.n, gProf.n ? (double)tot / gProf.n : 0, (double)gProf.t[0] / tot, (double)gProf.t[1] / tot, (double)gProf.t[2] / tot, (double)gProf.t[3] / tot, (double)gProf.t[4] / tot,
                gProf.n ? (double)gProf.cand / gProf.n : 0, gProf.n ? (double)gProf.around / gProf.n : 0, gProf.n ? (double)gProf.unc / gProf.n : 0, (unsigned long long)st.halvings, (unsigned long long)gProf.covers, (unsigned long long)tot,
                (unsigned long long)gProf.r[0], (unsigned long long)gProf.r[1], (unsigned long long)gProf.r[2], (unsigned long long)gProf.r[3], (unsigned long long)gProf.r[4]);
            sh.event(b);
        }
#endif
    }

    // ---- checkpointing: resuming reproduces the uninterrupted run step for step ------------

    checkpoint::Stored stored() const {
        checkpoint::Stored s;
        s.worker = id; s.sessions = sessions; s.cap = st.cap; s.b = st.b; s.rng = rng;
        s.step = step; s.accepted = accepted; s.lastImprove = lastImprove; s.restarts = restarts; s.cycle = cycle; s.usedSeconds = usedSeconds;
        s.solved = solved; s.best = best; s.aim = aim; s.overallSize = overallSize; s.overall = overall;
        s.lineage = lineage; s.eliteCover = eliteCover;
        if (!eliteCover.empty()) s.eliteHash = checkpoint::rawHash(coverText(checkpoint::coverOf(eliteCover.data(), eliteCover.size() / cfg.k, cfg.k, cfg.k)));
        s.frozenMasks = frozenMasks; s.frozen = frozen; s.frozenStalls = frozenStalls; s.bestPts = bestPts; s.tabu = tabu; s.pts = st.pts; s.unc = st.unc;
        s.weights.reserve(st.cell.size());
        for (auto& c : st.cell) s.weights.push_back(c.w);
        s.useWeights = useWeights; s.localMin = localMin; s.wcap = wcap; s.forgetEps = forgetEps; s.delta = delta;
        s.rescales = rescales; s.abandons = abandons; s.attemptStart = attemptStart; s.uRef = uRef; s.nwPhase = nwPhase; s.phaseSwitchStep = phaseSwitchStep;
        s.stamp = stamp; s.th = st.th; s.groupLeft = groupLeft; s.groupTemperature = groupTemperature; s.numerics = checkpoint::numerics(cfg);
        s.uncSum = uncSum; s.uncN = uncN; s.pairEvals = pairEvals; s.uncEvals = uncEvals; s.halvings = st.halvings;
        return s;
    }
    Shared::Kept save() const {      // where the state is now
        if (cfg.dir.empty()) return {};
        const std::string data = checkpoint::pack({checkpoint::identityText(), checkpoint::configurationText(cfg), checkpoint::sessionText(cfg, sessions), stored()});
#ifdef COVSEARCH_CHECK_SAVES      // only in a test program: every state that is saved must pass the checks of loading
        const checkpoint::File again = checkpoint::unpack(data, checkpoint::limitsOf(cfg, st.cap), &cfg);      // with sameRun()
        checkpoint::sameNumbers(again, cfg);
        checkpoint::check(again.state, cfg, id, st.cap);
        ++COVSEARCH_CHECK_SAVES;
#endif
        return sh.keep(ckptPath(), data, true, id, step);
    }
    static bool exists(const fs::path& p) { std::error_code e; return fs::exists(p, e) || e; }      // in doubt: yes
    static fs::path otherState(const fs::path& p) {
        for (const fs::path& q : otherNames(p)) if (exists(q)) return q;
        return {};
    }
    static bool hasState(const Config& c, int id) {
        const fs::path p = stateName(c, id);
        return exists(p) || exists(previousName(p)) || !otherState(p).empty();
    }
    // "" if the checkpoint of this worker has its right name and no state has another one, so that readState() can take it. Otherwise the
    // reason. For the last error of a run (N4-05-03). An older checkpoint is enough: a resume begins there.
    std::string notReady() const {
        if (const fs::path other = otherState(ckptPath()); !other.empty()) return "worker " + std::to_string(id) + " has a state under another name, " + utf8(other);
        return exists(ckptPath()) ? "" : "worker " + std::to_string(id) + " has no checkpoint";
    }
    // Runs `step`, and adds the file and the way to its previous copy to the message of an error.
    template <class F> static void aboutState(const fs::path& p, F&& step) {
        try { step(); }
        catch (const std::exception& e) { throw std::runtime_error(errorText(e) + ". Checkpoint: " + utf8(p) + "." + (exists(previousName(p)) ? previousAdvice(p) : " There is no previous copy")); }
    }
    static std::string previousAdvice(const fs::path& p) {
        return " The previous copy is " + utf8(previousName(p)) + ". It is not taken automatically: to use it, give it the name of the checkpoint";
    }
    // Reads and examines the checkpoint of a worker. No structure of the search is built. A missing file is an error (N1-06).
    // Nothing but the current file is ever taken: the previous copy is only named (N1-04).
    static checkpoint::Stored readState(const Config& c, int id) {
        const fs::path p = stateName(c, id), other = otherState(p);
        if (!other.empty()) throw std::runtime_error(utf8(other) + " can hold a later state than " + utf8(p) + ". Keep the right one under the name of the checkpoint and move the other one away");
        if (!exists(p)) throw std::runtime_error("the checkpoint " + utf8(p) + " is missing." +
            (exists(previousName(p)) ? previousAdvice(p) : " --resume 1 needs the state of every worker. For a new run leave --resume out and use another folder"));
        std::string data;
        std::error_code ec;      // a file that is too large is refused before it is read (review of 1.0.0, S6)
        if (const auto n = fs::file_size(p, ec); !ec && n > checkpoint::MAX_FILE)
            aboutState(p, [&] { checkpoint::refuse("length", "a file of " + std::to_string(n) + " bytes is larger than a checkpoint may be (" + std::to_string(checkpoint::MAX_FILE) + " bytes). It was not read"); });
        const std::string why = saving::Patience{RETRY_SECONDS}([&]() -> std::string {      // a file in use is not a missing file
            try { data = readFile(p, utf8(p), checkpoint::MAX_FILE); return ""; }
            catch (const std::exception& e) { return e.what(); }
        });
        if (!why.empty()) throw std::runtime_error(why);
        checkpoint::Stored state;
        aboutState(p, [&] { state = examined(data, c, id); });
        return state;
    }
    static checkpoint::Stored examined(const std::string& data, const Config& c, int id) {
        checkpoint::File f = checkpoint::unpack(data, checkpoint::limitsOf(c, capacity(c)), &c);      // with sameRun(), before the state
        checkpoint::sameNumbers(f, c);
        checkpoint::check(f.state, c, id, capacity(c));
        return std::move(f.state);
    }
    // Continues from a state that has passed all checks.
    void restore(const checkpoint::Stored& s) {
        rng = s.rng; step = s.step; accepted = s.accepted; lastImprove = s.lastImprove; restarts = s.restarts; cycle = s.cycle; usedSeconds = s.usedSeconds;
        solved = s.solved; best = s.best; aim = s.aim; overallSize = s.overallSize; overall = s.overall;
        lineage = s.lineage; eliteCover = s.eliteCover; frozenMasks = s.frozenMasks; frozenStalls = s.frozenStalls; bestPts = s.bestPts; tabu = s.tabu;
        delta = s.delta; rescales = s.rescales; abandons = s.abandons; attemptStart = s.attemptStart; uRef = s.uRef;
        nwPhase = s.nwPhase != 0; phaseSwitchStep = s.phaseSwitchStep; stamp = s.stamp;
        groupLeft = s.groupLeft; groupTemperature = s.groupTemperature;
        for (size_t r = 0; r < s.weights.size(); ++r) st.cell[r].w = s.weights[r];
        st.clear(false);
        st.rebuildHeavy();
        for (int a = 0; a < s.b; ++a) st.push(&s.pts[(size_t)a * MAXK]);
        frozen = s.frozen;      // the places as they were: refreeze() would also freeze a free block that is equal to a frozen one (N4-04-01)
        frozenCount = 0;
        for (u64 x : frozen) frozenCount += popcnt(x);
        relockAll();
        st.unc = s.unc;  // the order matters for exact replay. check() has compared the sets
        for (size_t j = 0; j < s.unc.size(); ++j) st.upos[s.unc[j]] = (i32)j;
        st.audit();
        st.th = s.th;    // stage 6: the rebuild above mixed into the hash; restore the saved one
        st.halvings = trH0 = s.halvings;
        uncSum = s.uncSum; uncN = s.uncN; pairEvals = s.pairEvals; uncEvals = s.uncEvals;
        loaded = {uncSum, uncN, pairEvals, uncEvals};
        sessions = s.sessions + 1;
    }
    bool load() {      // true, or an error
        const checkpoint::Stored s = readState(cfg, id);
        aboutState(ckptPath(), [&] { restore(s); });
        return true;
    }
    // The smallest covering of this worker if it is below --lowest-target; otherwise empty. A run can stop between a covering and its
    // report, so the present blocks count too.
    Cover belowLimit() const {
        Cover c;
        if (!eliteCover.empty()) c = checkpoint::coverOf(eliteCover.data(), eliteCover.size() / cfg.k, cfg.k, cfg.k);
        if (st.unc.empty()) {
            const Cover now = present();
            if (c.empty() || now.size() < c.size()) c = now;
        }
        return (int)c.size() < cfg.lowestTarget ? c : Cover{};
    }
    std::string coveringBase(const Cover& c) const { return "cover_" + std::to_string(cfg.v) + "_" + std::to_string(cfg.k) + "_" + std::to_string(cfg.t) + "_" + std::to_string(c.size()); }
    fs::path fileOf(const Cover& c) const { return Shared::fileOf(toPath(cfg.dir), coveringBase(c), 0, coverText(c), id); }
    // Where the covering is now. Names: Shared::keepCovering().
    fs::path keepCovering(const Cover& c, int n) {
        const Shared::Kept k = sh.keepCovering(toPath(cfg.dir), coveringBase(c), n, coverText(c), id, step);
        if (k.file.empty()) throw std::runtime_error("the covering with " + std::to_string(c.size()) + " blocks cannot be saved: " + k.problem);
        return k.file;
    }
    // The file of the smallest covering, if it is missing at a resume (N1-18).
    Cover smallest() const { return checkpoint::coverOf(eliteCover.data(), eliteCover.size() / cfg.k, cfg.k, cfg.k); }
    // Runs `step` at a resume, before any move. If it fails, the covering is still in the checkpoint, and the message says so (N4-05-01).
    template <class F> void stillInState(F&& step) const {
        try { step(); }
        catch (const std::exception& e) { throw std::runtime_error(errorText(e) + ". No worker has made a move, and no checkpoint was changed. " + preserved(ckptPath(), "Then remove the cause: ")); }
    }
    void restoreFile() {
        fs::path file;
        stillInState([&] { file = keepCovering(smallest(), 0); });
        char buf[128];
        std::snprintf(buf, sizeof buf, "\"worker\":%d,\"wall\":%.2f,\"step\":%llu,\"blocks\":%d", id, sh.elapsed(), (unsigned long long)step, solved);
        sh.event("{\"event\":\"cover_file_restored\",\"utc\":\"" + utcNow() + "\"," + buf + ",\"file\":" + jsonStr(utf8(file.filename())) + "}");
        sh.say(line("[%9.2fs] worker %d: the file of the covering with %d blocks was missing, written again -> ", solved) + utf8(file.filename()) + "\n");
    }
    // Section 6 of docs/CHECKPOINT_FORMAT.md: such a covering is reported again, without a move. A file that is missing is written.
    void reportBelow(const Cover& c) {
        fs::path file;
        std::string fields;
        stillInState([&] {
            file = keepCovering(c, 0);
            fields = checkedBelow(file, c.size(), cfg.v, cfg.k, cfg.t, cfg.lowestTarget);
        });
        solved = std::min(solved, (int)c.size());
        sh.reported(solved);
        char buf[96];
        std::snprintf(buf, sizeof buf, "\"wall\":%.2f,\"worker\":%d,\"step\":%llu", sh.elapsed(), id, (unsigned long long)step);
        sh.event("{\"event\":\"below_lowest_target\",\"utc\":\"" + utcNow() + "\"," + buf + fields + "}");
        sh.say(line("[%9.2fs] worker %d: covering with %d blocks, below --lowest-target -> ", (int)c.size()) + utf8(file.filename()) + "\n");
    }
    // The state holds a covering below the limit that no event names yet: the last session could not write its file, or was ended before.
    bool openBelow() const { return st.unc.empty() && (int)present().size() < cfg.lowestTarget && !reported(); }
    // It is reported as in the search, and the state is saved. No move and no random number (N4-05-01). If the program is ended between the
    // events and the state, or cannot save it, the next resume writes both events again (N4-05-04, section 4.4 of docs/RESUME_AND_STOP.md).
    void reportOpenBelow() {
        stillInState([&] { onCover(); });
        save();
    }
};

inline std::vector<std::string> searchOptions() {
    std::vector<std::string> names;
    for (const OptionRow& r : OPTION_TABLE) if (std::string("search") == r.command) names.push_back(r.name);
    return names;
}
// stage 4: one label set per line, 1-based. The file is read completely or refused (N1-35).
inline std::vector<Mask> parsePlanes(const std::string& s, const std::string& path, int v) {
    std::vector<Mask> out;
    Mask m;
    bool any = false, open = false;      // a point in this line; a number not ended yet
    int x = 0;
    auto endNumber = [&] {
        if (!open) return;
        const std::string where = path + ", line " + std::to_string(out.size() + 1);
        if (x < 1 || x > v) throw std::runtime_error(where + ": label out of range");
        if (m.has(x - 1)) throw std::runtime_error(where + ": label twice");
        m.set(x - 1);
        any = true; open = false; x = 0;
    };
    auto endLine = [&] { endNumber(); if (any) out.push_back(m); m = Mask{}; any = false; };
    for (char c : s) {
        if (c >= '0' && c <= '9') { open = true; x = std::min(x * 10 + (c - '0'), 100000); }
        else if (c == '\n') endLine();
        else if (c == ' ' || c == '\t' || c == '\r' || c == ',') endNumber();
        else throw std::runtime_error(path + ": unexpected character");
    }
    endLine();
    if (out.empty()) throw std::runtime_error(path + ": no label set");
    return out;
}
// Options that would be ignored, or that mean nothing together. The message names both (N1-07, N1-14, N1-15, N1-16, N1-22).
inline void refuseCombinations(const Options& o, const std::string& init) {
    for (auto& [name, values] : o.kv) if (const char* reason = Options::row("search", name).refused; *reason) throw std::runtime_error("--" + name + " is refused: " + reason);
    const std::string algo = o.text("algo");
    if (o.whole("w0") > 1 && algo == "sa") throw std::runtime_error("--w0 above 1 does not combine with --algo sa: annealing uses no weights, and its acceptance rule would be wrong");
    if (o.whole("w0") > 1 && o.whole("keep-weights") == 2) throw std::runtime_error("--w0 above 1 does not combine with --keep-weights 2: halving is only defined for --w0 1");
    if (o.flag("drop-hard") && o.whole("t") == 2) throw std::runtime_error("--drop-hard 1 needs --t 3: there are no hard sets for --t 2");
    for (auto& [name, values] : o.kv) if (const char* only = Options::row("search", name).algo; *only && algo != only) throw std::runtime_error("--" + name + " acts only with --algo " + only + ", not with --algo " + algo);
    if (o.has("parent") && init == "child") throw std::runtime_error("--parent is not used with --init child" + std::string(o.has("init") ? "" : ", which is taken because --child is given"));
}
// Reads the files and joins the options into a configuration. The values themselves were examined by Options::parse().
inline Config readConfig(const Options& o) {
    Config c;
    c.v = (int)o.whole("v"); c.k = (int)o.whole("k"); c.t = (int)o.whole("t");
    if (c.k <= c.t || c.v <= c.k || c.v >= MAXV || c.k > MAXK) throw std::runtime_error("--v, --k, --t: need t in {2,3}, t < k < v < 128, k <= 32");
    c.target = (int)o.whole("target");
    c.lowestTarget = (int)o.whole("lowest-target");
    if (c.target < c.lowestTarget) throw std::runtime_error("--target " + std::to_string(c.target) + " is below --lowest-target " + std::to_string(c.lowestTarget));
    if (o.has("start")) c.start = (int)o.whole("start");
    if (c.start && c.start < c.target) throw std::runtime_error("--start is below --target: need 1 <= target <= start");
    c.init = o.has("init") ? o.text("init") : o.has("child") ? "child" : o.has("parent") ? "exact" : "random";
    refuseCombinations(o, c.init);
    c.dir = o.text("dir");
    auto input = [&](const char* option, const std::string& path) {
        std::string s = readFile(toPath(path), path);
        c.inputs.push_back({option, path, s.size(), identity::sha256(s)});
        return s;
    };
    for (auto& f : o.list("child")) {
        c.children.push_back(parseCover(input("child", f), f, c.v, c.k));
        if (c.children.back().empty()) throw std::runtime_error("--child " + f + ": the file holds no block");      // review of 1.0.0, S5
    }
    for (auto& f : o.list("parent")) c.parents.push_back(parseCover(input("parent", f), f, c.v + 1, c.k));
    for (auto& p : c.parents) if (naiveUncovered(p, c.v + 1, c.k, c.t) != 0) throw std::runtime_error("a --parent file is not a covering");
    if (c.init == "child" && c.children.empty()) throw std::runtime_error("--init child needs --child");
    if (c.init != "child" && !c.children.empty()) throw std::runtime_error("--child is not used with --init " + c.init + ": the start is " + (c.init == "random" ? "random" : "made from --parent"));      // S5
    if (c.init == "random" && !c.parents.empty()) throw std::runtime_error("--parent is not used with --init random");      // S5
    if ((c.init == "pad" || c.init == "greedy" || c.init == "exact") && c.parents.empty()) throw std::runtime_error("this --init needs --parent");
    if (c.init == "random" && !c.start) c.start = c.target;
    c.algo = o.text("algo");
    c.threads = (int)o.whole("threads");
    c.seed = (u64)o.whole("seed");
    c.seconds = o.decimal("seconds");
    c.maxSteps = (u64)o.whole("max-steps");
    c.stall = (u64)o.whole("stall");
    c.reinit = o.decimal("reinit");
    c.redrop = o.decimal("redrop");
    c.drift = (u64)o.whole("drift");
    c.kick = (int)o.whole("kick");
    c.pool = (int)o.whole("pool");
    c.weights = o.flag("weights");
    c.localMin = o.flag("local-min");
    c.wcap = (int)o.whole("wcap");
    c.tenure = (int)o.whole("tenure");
    c.noise = o.decimal("noise");
    c.t0 = o.decimal("t0"); c.t1 = o.decimal("t1");
    c.resume = o.flag("resume");
    c.race = o.flag("race");
    c.exactR = (int)o.whole("exact-r");
    c.exactTries = (int)o.whole("exact-tries");
    c.exactNodes = (u64)o.whole("exact-nodes");
    c.exactMaxUnc = (int)o.whole("exact-max-unc");
    c.shrinkTries = (int)o.whole("shrink-tries");
    c.ckptSeconds = o.decimal("checkpoint");
    c.reportSeconds = o.decimal("report");
    c.screen = o.text("screen");
    c.priority = o.text("priority");
    c.audit = (u64)o.whole("audit");
    c.aspire = o.flag("aspire");
    c.elite = o.decimal("elite");
    c.mix = o.flag("mix");
    c.freeze = o.decimal("freeze");
    c.freezeStalls = (int)o.whole("freeze-stalls");
    c.keepWeights = (int)o.whole("keep-weights");
    c.dropWeighted = o.flag("drop-weighted");
    c.tieAge = o.flag("tie-age");
    c.dropHard = o.flag("drop-hard");
    c.w0 = (int)o.whole("w0");
    c.trace = (u64)o.whole("trace");
    if (o.has("planes")) { const std::string f = o.text("planes"); c.planes = parsePlanes(input("planes", f), f, c.v); }
    if (c.w0 > 1 && c.wcap < 1 << 20) throw std::runtime_error("--w0 above 1 needs --wcap 1048576");
    // stage 5
    for (auto& r : o.list("portfolio")) {
        size_t a = 0;
        for (size_t b; (b = r.find(',', a)) != std::string::npos; a = b + 1) c.portfolio.push_back(r.substr(a, b - a));
        c.portfolio.push_back(r.substr(a));
    }
    for (auto& r : c.portfolio) Rule::parse(r);
    if (o.has("forget")) c.forget = o.decimal("forget");
    c.abandon = (u64)o.whole("abandon");
    c.abandonGrow = o.decimal("abandon-grow");
    c.abandonFloor = (int)o.whole("abandon-floor");
    c.levelWls2 = o.flag("level-wls2");
    if ((!c.portfolio.empty() || c.forget >= 0) && (c.mix || c.w0 != 1)) throw std::runtime_error("--portfolio / --forget do not combine with --mix or --w0");
    if (!c.portfolio.empty() && c.forget >= 0) throw std::runtime_error("give --forget inside --portfolio (fE / gE)");
    // stage 6
    { const std::string g = o.text("gain-eval"); c.gainEval = g == "uncov" ? 0 : g == "pairs" ? 1 : 2; }
#if !(defined(OPT_EVAL) && defined(OPT_ULIST))
    if (c.gainEval) throw std::runtime_error("--gain-eval pairs/auto needs the " + std::string(identity::PROGRAM) + "_fast build");
#endif
    if (o.has("nw-until-unc")) c.nwUntilUnc = o.whole("nw-until-unc");
    c.nwUntilStall = (u64)o.whole("nw-until-stall");
    if (const size_t n = checkpoint::configurationText(c).size(); n > checkpoint::MAX_TEXT)      // a checkpoint must be readable again (review of 1.0.0, S1)
        throw std::runtime_error("the options and input files take " + std::to_string(n) + " bytes in a checkpoint, more than " + std::to_string(checkpoint::MAX_TEXT) + ". Give fewer --child, --parent or --planes files");
    return c;
}

// Every option of searchOptions() with the value that the search uses, as JSON (N1-09). null: switched off or without a value.
// The names have _ instead of -. The seed is a text, because JSON numbers are not exact above 2^53.
inline std::string optionsJson(const Config& c, const Options& o) {
    std::map<std::string, std::string> m;
    auto text = [&](const char* n, const std::string& x) { m[n] = jsonStr(x); };
    auto whole = [&](const char* n, i64 x) { m[n] = std::to_string(x); };
    auto wholeOrOff = [&](const char* n, i64 x, bool on) { m[n] = on ? std::to_string(x) : "null"; };
    auto real = [&](const char* n, double x) { m[n] = jsonNumber(x); };
    auto realOrOff = [&](const char* n, double x, bool on) { m[n] = on ? jsonNumber(x) : "null"; };
    auto truth = [&](const char* n, bool x) { m[n] = x ? "true" : "false"; };
    whole("v", c.v); whole("k", c.k); whole("t", c.t); whole("target", c.target); whole("lowest-target", c.lowestTarget); text("dir", c.dir);
    wholeOrOff("start", c.start, c.start != 0); text("init", c.init); text("algo", c.algo);
    m["child"] = jsonList(o.list("child"), true); m["parent"] = jsonList(o.list("parent"), true);
    whole("threads", c.threads); text("seed", std::to_string(c.seed)); realOrOff("seconds", c.seconds, c.seconds != 0);
    wholeOrOff("max-steps", (i64)c.maxSteps, c.maxSteps != 0); wholeOrOff("stall", (i64)c.stall, c.stall != 0);
    real("reinit", c.reinit); real("redrop", c.redrop); whole("drift", (i64)c.drift); whole("kick", c.kick); whole("pool", c.pool);
    truth("weights", c.weights); truth("local-min", c.localMin); whole("wcap", c.wcap); whole("tenure", c.tenure); real("noise", c.noise);
    real("t0", c.t0); real("t1", c.t1); truth("resume", c.resume); real("checkpoint", c.ckptSeconds); real("report", c.reportSeconds); truth("race", c.race);
    whole("exact-r", c.exactR); whole("exact-tries", c.exactTries); whole("exact-nodes", (i64)c.exactNodes); whole("exact-max-unc", c.exactMaxUnc); whole("shrink-tries", c.shrinkTries);
    text("screen", c.screen); text("priority", o.text("priority")); wholeOrOff("audit", (i64)c.audit, c.audit != 0); truth("aspire", c.aspire); real("elite", c.elite); truth("mix", c.mix);
    real("freeze", c.freeze); whole("freeze-stalls", c.freezeStalls); whole("keep-weights", c.keepWeights); truth("drop-weighted", c.dropWeighted);
    truth("tie-age", c.tieAge); truth("drop-hard", c.dropHard); whole("w0", c.w0); m["planes"] = o.has("planes") ? jsonStr(o.text("planes")) : "null";
    wholeOrOff("trace", (i64)c.trace, c.trace != 0); m["portfolio"] = jsonList(c.portfolio, true); realOrOff("forget", c.forget, c.forget >= 0);
    wholeOrOff("abandon", (i64)c.abandon, c.abandon != 0); realOrOff("abandon-grow", c.abandonGrow, c.abandonGrow > 0); whole("abandon-floor", c.abandonFloor);
    truth("level-wls2", c.levelWls2); text("gain-eval", c.gainEval == 0 ? "uncov" : c.gainEval == 1 ? "pairs" : "auto");
    wholeOrOff("nw-until-unc", c.nwUntilUnc, c.nwUntilUnc >= 0); wholeOrOff("nw-until-stall", (i64)c.nwUntilStall, c.nwUntilStall != 0);
    auto name = [](std::string n) { std::replace(n.begin(), n.end(), '-', '_'); return n; };
    std::string all;
    size_t seen = 0;
    for (const std::string& n : searchOptions()) {
        if (!m.count(n)) continue;
        all += (all.empty() ? "" : ",") + jsonStr(name(n)) + ":" + m[n];
        ++seen;
    }
    if (seen != m.size() || seen != searchOptions().size()) throw std::runtime_error("internal error: the record of the options is not complete");
    std::vector<std::string> given;
    for (auto& [n, values] : o.kv) given.push_back(name(n));
    std::vector<std::string> rules;
    for (int i = 0; i < c.threads && c.algo != "sa"; ++i) {      // annealing uses no weights: null
        const Rule r = Rule::of(c, i);
        rules.push_back(std::string("{\"weights\":") + (r.weights ? "true" : "false") + ",\"cap\":" + std::to_string(r.wcap) + ",\"local_min\":" + (r.localMin ? "true" : "false") +
            ",\"forget\":" + (r.forget < 0 ? "null" : jsonNumber(r.forget)) + "}");
    }
    return ",\"options\":{" + all + "},\"options_given\":" + jsonList(given, true) + ",\"weight_rule_per_worker\":" + (c.algo == "sa" ? "null" : jsonList(rules, false));
}
