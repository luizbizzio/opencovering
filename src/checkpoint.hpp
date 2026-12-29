// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Luiz Bizzio
// Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
// Checkpoint format 2 (N4 steps 4c to 4f). The specification of every rule is docs/CHECKPOINT_FORMAT.md.
//
// Included by worker.hpp after Config and Rule. pack() writes a file, unpack() reads it, sameRun() compares program and options (with a
// Config, unpack() calls it before the state is read, because the lengths of the state depend on the options),
// sameNumbers() the results of log and pow, and check() examines the meaning of every field. No structure of the search is built
// before all of them have passed.
#pragma once
#include <array>
#include <bit>
#if defined(__linux__)
#include <elf.h>
#include <gnu/libc-version.h>
#include <link.h>
#include <sys/auxv.h>
#endif

namespace checkpoint {

inline constexpr char MAGIC[] = "COVSCKPT", OLD_MAGIC[] = "COVCKP06";
inline constexpr u32 FORMAT = 2;              // 1: without `frozen` and `numerics`
inline constexpr u64 MAX_FILE = 1u << 30, MAX_IDENTITY = 1u << 16, MAX_TEXT = 1u << 20;
inline constexpr int NONE = 1 << 30;         // no covering yet
inline constexpr int GROUP = 1024;           // proposals of annealing at one temperature
inline constexpr u64 LONGEST = 1u << 20;     // group starts in the fingerprint `numerics`
static_assert(std::endian::native == std::endian::little && sizeof(Rng) == 32 && sizeof(Mask) == 16);

[[noreturn]] inline void refuse(const std::string& field, const std::string& reason) { throw std::runtime_error("checkpoint field " + field + ": " + reason); }

// The state of a worker, in the order of the file.
struct Stored {
    i32 worker = 0;
    u32 sessions = 1;
    i32 cap = 0, b = 0;
    Rng rng;
    u64 step = 0, accepted = 0, lastImprove = 0, restarts = 0, cycle = 0;
    double usedSeconds = 0;
    i32 solved = 0, best = 0, aim = 0, overallSize = 0, overall = 0;
    std::vector<u8> lineage, eliteCover;
    std::array<u8, 32> eliteHash{};
    std::vector<Mask> frozenMasks;
    std::vector<u64> frozen;                 // the frozen places. A free block can be equal to a frozen one, so the masks are not enough
    i32 frozenStalls = 0;
    std::vector<u8> bestPts;
    std::vector<u64> tabu;
    std::vector<u8> pts;
    std::vector<u32> unc;
    std::vector<i32> weights;
    u8 useWeights = 0, localMin = 0;
    i32 wcap = 0;
    double forgetEps = 0, delta = 0;
    u64 rescales = 0, abandons = 0, attemptStart = 0;
    i64 uRef = 0;
    u8 nwPhase = 0;
    u64 phaseSwitchStep = 0;
    std::vector<u64> stamp;
    u64 th = 0;
    i32 groupLeft = 0;                       // annealing: proposals left in the open group, and its temperature. 0: none is open
    float groupTemperature = 0;
    std::array<u8, 32> numerics{};           // annealing: fingerprint of the numbers that log and pow give
    u64 uncSum = 0, uncN = 0, pairEvals = 0, uncEvals = 0, halvings = 0;

    template <class S, class F> static void each(S& s, F&& f) {      // f(name, field)
        f("worker", s.worker); f("sessions", s.sessions); f("cap", s.cap); f("b", s.b); f("rng", s.rng); f("step", s.step); f("accepted", s.accepted);
        f("lastImprove", s.lastImprove); f("restarts", s.restarts); f("cycle", s.cycle); f("usedSeconds", s.usedSeconds); f("solved", s.solved); f("best", s.best);
        f("aim", s.aim); f("overallSize", s.overallSize); f("overall", s.overall); f("lineage", s.lineage); f("eliteCover", s.eliteCover); f("eliteHash", s.eliteHash);
        f("frozenMasks", s.frozenMasks); f("frozen", s.frozen); f("frozenStalls", s.frozenStalls); f("bestPts", s.bestPts); f("tabu", s.tabu); f("pts", s.pts); f("unc", s.unc);
        f("weights", s.weights); f("useWeights", s.useWeights); f("localMin", s.localMin); f("wcap", s.wcap); f("forgetEps", s.forgetEps); f("delta", s.delta);
        f("rescales", s.rescales); f("abandons", s.abandons); f("attemptStart", s.attemptStart); f("uRef", s.uRef); f("nwPhase", s.nwPhase);
        f("phaseSwitchStep", s.phaseSwitchStep); f("stamp", s.stamp); f("th", s.th); f("groupLeft", s.groupLeft); f("groupTemperature", s.groupTemperature); f("numerics", s.numerics);
        f("uncSum", s.uncSum); f("uncN", s.uncN); f("pairEvals", s.pairEvals); f("uncEvals", s.uncEvals); f("halvings", s.halvings);
    }
};

struct File { std::string identity, configuration, session; Stored state; };

// ---- texts ---------------------------------------------------------------------------------------

// Options of a session, which may differ in a resume, and options that are refused with any value. Every other option is in the
// configuration text and must be equal.
inline const std::vector<std::string> MAY_DIFFER = {"max-steps", "seconds", "report", "checkpoint", "priority", "audit", "dir", "resume", "screen"};      // screen: 0.2.0, only the output
inline const std::vector<std::string> NOT_STORED = {"exact-r", "exact-tries", "exact-nodes", "exact-max-unc", "shrink-tries"};

inline std::string decimal(double x) {       // the shortest text that reads back to the same number
    char buf[40];
    return std::string(buf, std::to_chars(buf, buf + sizeof buf, x).ptr);
}
inline std::array<u8, 32> rawHash(const std::string& data) {
    const std::string hex = identity::sha256(data);
    std::array<u8, 32> r;
    for (int i = 0; i < 32; ++i) r[i] = (u8)std::stoi(hex.substr((size_t)2 * i, 2), nullptr, 16);
    return r;
}
inline const std::string& programFile() {    // SHA-256 of the running program, read once
    static const std::string hash = identity::executableSha256();
    return hash;
}

inline std::string identityText() {
    return std::string("program=") + identity::PROGRAM + "\nversion=" + identity::VERSION + "\nvariant=" + identity::VARIANT + "\nsource_tree_hash=" + COVSEARCH_SOURCE_TREE_HASH +
        "\ncompiler=" + COVSEARCH_COMPILER + "\ncompiler_options=" + identity::OPTIONS + "\n";
}

// The effective value of every option that must be equal, in the order of the table. "none": switched off or not given.
inline std::string configurationText(const Config& c) {
    std::map<std::string, std::vector<std::string>> m;
    auto whole = [&](const char* n, i64 x, bool on = true) { m[n] = {on ? std::to_string(x) : "none"}; };
    auto real = [&](const char* n, double x, bool on = true) { m[n] = {on ? decimal(x) : "none"}; };
    auto files = [&](const char* n, const std::vector<std::string>& contents) {      // size and hash of each file. Test programs have no files: hash of the content
        std::vector<std::string>& lines = m[n];
        for (const InputFile& f : c.inputs) if (f.option == n) lines.push_back(std::to_string(f.bytes) + " " + f.sha256);
        if (lines.empty()) for (const std::string& x : contents) lines.push_back("content " + identity::sha256(x));
        if (lines.empty()) lines.push_back("none");
    };
    auto points = [](const std::vector<Cover>& covers) {
        std::vector<std::string> r;
        for (const Cover& x : covers) { r.emplace_back(); for (const Block& p : x) r.back().append(p.begin(), p.end()); }
        return r;
    };
    whole("v", c.v); whole("k", c.k); whole("t", c.t); whole("target", c.target); whole("lowest-target", c.lowestTarget); whole("start", c.start, c.start != 0);
    m["init"] = {c.init}; m["algo"] = {c.algo};
    files("child", points(c.children)); files("parent", points(c.parents));
    files("planes", c.planes.empty() ? std::vector<std::string>{} : std::vector<std::string>{std::string((const char*)c.planes.data(), c.planes.size() * sizeof(Mask))});
    whole("threads", c.threads); m["seed"] = {std::to_string(c.seed)}; whole("stall", (i64)c.stall, c.stall != 0); real("reinit", c.reinit); real("redrop", c.redrop);
    whole("drift", (i64)c.drift); whole("kick", c.kick); whole("pool", c.pool); whole("weights", c.weights); whole("local-min", c.localMin); whole("wcap", c.wcap);
    whole("tenure", c.tenure); real("noise", c.noise); real("t0", c.t0); real("t1", c.t1); whole("race", c.race); whole("aspire", c.aspire); real("elite", c.elite);
    whole("mix", c.mix); real("freeze", c.freeze); whole("freeze-stalls", c.freezeStalls); whole("keep-weights", c.keepWeights); whole("drop-weighted", c.dropWeighted);
    whole("tie-age", c.tieAge); whole("drop-hard", c.dropHard); whole("w0", c.w0); whole("trace", (i64)c.trace, c.trace != 0);
    std::string rules;
    for (const std::string& r : c.portfolio) rules += (rules.empty() ? "" : ",") + r;
    m["portfolio"] = {rules.empty() ? "none" : rules};
    real("forget", c.forget, c.forget >= 0); whole("abandon", (i64)c.abandon, c.abandon != 0); real("abandon-grow", c.abandonGrow, c.abandonGrow > 0);
    whole("abandon-floor", c.abandonFloor); whole("level-wls2", c.levelWls2); m["gain-eval"] = {c.gainEval == 0 ? "uncov" : c.gainEval == 1 ? "pairs" : "auto"};
    whole("nw-until-unc", c.nwUntilUnc, c.nwUntilUnc >= 0); whole("nw-until-stall", (i64)c.nwUntilStall, c.nwUntilStall != 0);
    std::string all;
    size_t written = 0;
    auto in = [](const std::vector<std::string>& list, const std::string& n) { return std::find(list.begin(), list.end(), n) != list.end(); };
    for (const OptionRow& r : OPTION_TABLE) {
        if (std::string("search") != r.command || in(MAY_DIFFER, r.name) || in(NOT_STORED, r.name)) continue;
        if (!m.count(r.name)) throw std::runtime_error("internal error: --" + std::string(r.name) + " has no rule for a resume");
        for (const std::string& x : m[r.name]) all += std::string(r.name) + "=" + x + "\n";
        ++written;
    }
    if (written != m.size()) throw std::runtime_error("internal error: the configuration text names an unknown option");
    return all;
}

// The library that gives log and pow, with its version. Information only: sameNumbers() compares the numbers themselves.
// Windows: ucrtbase.dll and its version, or, with the static runtime (since 2026-12-28), the copy of the UCRT in the program file.
// Linux: the version of glibc; a statically linked program (no program interpreter) carries its own copy.
inline std::string mathLibrary() {
#ifdef _WIN32
#ifndef _DLL      // static runtime (/MT): log and pow come from the copy in the program, even if Windows loads ucrtbase.dll for itself
    return "UCRT (static, in the program file)";
#endif
    const HMODULE m = GetModuleHandleW(L"ucrtbase.dll");
    const HRSRC r = m ? FindResourceW(m, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(16)) : nullptr;      // 16: RT_VERSION
    const HGLOBAL g = r ? LoadResource(m, r) : nullptr;
    const char* p = g ? (const char*)LockResource(g) : nullptr;
    const size_t size = p ? SizeofResource(m, r) : 0;
    for (size_t a = 0; a + 16 <= size; a += 4) {      // VS_FIXEDFILEINFO: signature, version of the structure, version of the file
        u32 x[4];
        std::memcpy(x, p + a, sizeof x);
        if (x[0] == 0xfeef04bd) return "ucrtbase.dll " + std::to_string(x[2] >> 16) + "." + std::to_string(x[2] & 0xffff) + "." + std::to_string(x[3] >> 16) + "." + std::to_string(x[3] & 0xffff);
    }
#elif defined(__linux__)
    bool shared = false;
    const auto* h = (const ElfW(Phdr)*)getauxval(AT_PHDR);
    for (unsigned long i = 0, n = getauxval(AT_PHNUM); h && i < n; ++i) shared = shared || h[i].p_type == PT_INTERP;
    return std::string("glibc ") + gnu_get_libc_version() + (shared ? "" : " (static, in the program file)");
#endif
    return "unknown";
}

// Information only. The hash of the program file is used if the hash of the sources is not known.
inline std::string sessionText(const Config& c, u32 session) {
    auto line = [](const std::string& name, std::string x) { for (char& ch : x) if ((unsigned char)ch < 32) ch = ' '; return name + "=" + x + "\n"; };
    std::string s = line("session", std::to_string(session)) + line("utc", utcNow()) + line("commit", COVSEARCH_COMMIT) + line("commit_state", COVSEARCH_COMMIT_STATE) +
        line("program_file", programFile()) + line("math_library", mathLibrary()) + line("max-steps", c.maxSteps ? std::to_string(c.maxSteps) : "none") + line("seconds", c.seconds ? decimal(c.seconds) : "none") +
        line("report", decimal(c.reportSeconds)) + line("checkpoint", decimal(c.ckptSeconds)) + line("priority", c.priority) + line("audit", c.audit ? std::to_string(c.audit) : "none") +
        line("dir", c.dir) + line("resume", c.resume ? "1" : "0");
    for (const InputFile& f : c.inputs) s += line(f.option + "_path", f.path);
    return s.size() <= MAX_TEXT ? s : line("session", std::to_string(session)) + line("program_file", programFile());
}

// ---- the file ------------------------------------------------------------------------------------

struct Writer {
    std::string s;
    template <class X> void raw(const X& x) { static_assert(std::is_trivially_copyable_v<X>); s.append((const char*)&x, sizeof x); }
    void text(const std::string& x) { raw((u64)x.size()); s += x; }
    template <class X> void operator()(const char*, const X& x) { raw(x); }
    template <class X> void operator()(const char*, const std::vector<X>& x) { raw((u64)x.size()); if (!x.empty()) s.append((const char*)x.data(), x.size() * sizeof(X)); }
};

inline std::string pack(const File& f) {
    if (f.identity.size() > MAX_IDENTITY || f.configuration.size() > MAX_TEXT || f.session.size() > MAX_TEXT)      // the limits of unpack() (S1)
        throw std::runtime_error("the identity, options or session text is longer than a checkpoint may hold");
    Writer o;
    o.s.append(MAGIC, 8);
    o.raw(FORMAT); o.raw((u64)0);
    o.text(f.identity); o.text(f.configuration); o.text(f.session);
    Stored::each(f.state, o);
    const u64 size = o.s.size() + 32;
    if (size > MAX_FILE) throw std::runtime_error("the state is larger than a checkpoint may be");
    std::memcpy(&o.s[12], &size, sizeof size);
    const std::array<u8, 32> h = rawHash(o.s);
    o.s.append((const char*)h.data(), h.size());
    return o.s;
}

// Largest number of entries of each list, from the options and not from the file.
struct Limits {
    size_t cap, k, stride, sets;
    size_t of(const std::string& name) const {
        if (name == "lineage" || name == "eliteCover" || name == "bestPts") return cap * k;
        if (name == "tabu") return cap * stride;
        if (name == "pts") return cap * MAXK;
        if (name == "unc" || name == "weights") return sets;
        if (name == "stamp" || name == "frozenMasks") return cap;
        if (name == "frozen") return (cap + 63) / 64;
        throw std::runtime_error("internal error: a list without a limit");
    }
};
inline Limits limitsOf(const Config& c, int cap) {
    const size_t v = (size_t)c.v;
    return {(size_t)cap, (size_t)c.k, (v + 15) / 16 * 16, c.t == 3 ? v * (v - 1) * (v - 2) / 6 : v * (v - 1) / 2};
}

struct Reader {      // a length is compared with its limit and with the rest of the file before memory is reserved
    const std::string& s;
    const Limits& limits;
    size_t at, end;
    void bytes(const std::string& name, void* to, size_t n) {
        if (n > end - at) refuse(name, "the file ends before it");
        if (n) std::memcpy(to, &s[at], n);
        at += n;
    }
    u64 number(const std::string& name) { u64 n; bytes(name, &n, sizeof n); return n; }
    std::string text(const std::string& name, u64 limit) {
        const u64 n = number(name);
        if (n > limit || n > end - at) refuse(name, "a length of " + std::to_string(n) + " bytes is not possible");
        at += n;
        return s.substr(at - n, n);
    }
    template <class X> void operator()(const char* name, X& x) { static_assert(std::is_trivially_copyable_v<X>); bytes(name, &x, sizeof x); }
    template <class X> void operator()(const char* name, std::vector<X>& x) {
        const u64 n = number(name);
        if (n > limits.of(name) || n > (end - at) / sizeof(X)) refuse(name, std::to_string(n) + " entries are not possible");
        x.resize(n);
        bytes(name, x.data(), n * sizeof(X));
    }
};

inline void sameRun(const File& f, const Config& c);

// same: the options now. Then program and options are compared before the state is read, so that another option is named as such and
// not as a length of the state that does not fit it. The checksum and the lengths of the texts are tested before, as for every file.
inline File unpack(const std::string& s, const Limits& limits, const Config* same = nullptr) {
    if (s.size() < 8 || s.compare(0, 8, MAGIC) != 0) refuse("identifier", "this is not a checkpoint of this program");
    if (s.size() < 52 || s.size() > MAX_FILE) refuse("length", "a file of " + std::to_string(s.size()) + " bytes is not complete");
    u32 format; u64 size;
    std::memcpy(&format, &s[8], sizeof format);
    std::memcpy(&size, &s[12], sizeof size);
    if (format == 1) refuse("format", "format 1, which this program does not read. The programs from commit 1deeae9 to 30edacd of covering-search wrote it. Continue with the one that wrote it: log.jsonl of the folder can name it. The checkpoint was not changed");
    if (format != FORMAT) refuse("format", format > FORMAT ? "format " + std::to_string(format) + ", written by a newer program" : "unknown format " + std::to_string(format));
    if (size != s.size()) refuse("length", "the file has " + std::to_string(s.size()) + " bytes and says " + std::to_string(size));
    const std::array<u8, 32> h = rawHash(s.substr(0, s.size() - 32));
    if (std::memcmp(h.data(), &s[s.size() - 32], 32) != 0) refuse("checksum", "the content was changed or damaged");
    Reader i{s, limits, 20, s.size() - 32};
    File f;
    f.identity = i.text("identity", MAX_IDENTITY); f.configuration = i.text("configuration", MAX_TEXT); f.session = i.text("session", MAX_TEXT);
    if (same) sameRun(f, *same);
    Stored::each(f.state, i);
    if (i.at != i.end) refuse("end", std::to_string(i.end - i.at) + " bytes after the state");
    return f;
}

// ---- same program, same options ------------------------------------------------------------------

inline std::vector<std::pair<std::string, std::string>> linesOf(const std::string& text) {      // (name, value)
    std::vector<std::pair<std::string, std::string>> r;
    for (size_t a = 0; a < text.size();) {
        const size_t end = std::min(text.find('\n', a), text.size()), sign = std::min(text.find('=', a), end);
        r.push_back({text.substr(a, sign - a), sign < end ? text.substr(sign + 1, end - sign - 1) : ""});
        a = end + 1;
    }
    return r;
}
inline std::string valueOf(const std::string& text, const std::string& name) {
    for (auto& [n, x] : linesOf(text)) if (n == name) return x;
    return "unknown";
}
// "" if equal. Otherwise the first difference with both values. except: a name that is not compared here.
inline std::string firstDifference(const std::string& stored, const std::string& now, const std::string& except = "") {
    if (stored == now) return "";
    const auto a = linesOf(stored), b = linesOf(now);
    auto shown = [](const std::string& x) { return x.size() > 300 ? x.substr(0, 300) + "..." : x; };
    for (size_t i = 0; i < std::max(a.size(), b.size()); ++i) {
        if (i < a.size() && i < b.size() && (a[i] == b[i] || (a[i].first == except && b[i].first == except))) continue;
        const bool other = i < a.size() && i < b.size() && a[i].first != b[i].first;      // one text has more lines of the option before
        if (i >= a.size() || (other && i && b[i].first == b[i - 1].first)) return shown(b[i].first) + " is not in the checkpoint, and " + shown(b[i].second) + " now";
        if (i >= b.size() || other) return shown(a[i].first) + " is " + shown(a[i].second) + " in the checkpoint, and missing now";
        return shown(a[i].first) + " is " + shown(a[i].second) + " in the checkpoint, and " + shown(b[i].second) + " now";
    }
    return except.empty() ? "the texts are written in another way" : "";
}

inline void sameRun(const File& f, const Config& c) {
    const std::string now = identityText(), hash = "source_tree_hash", unknown = "unknown";
    const std::string there = valueOf(f.identity, hash), here = valueOf(now, hash), file = valueOf(f.session, "program_file"), commit = valueOf(f.session, "commit"), state = valueOf(f.session, "commit_state");
    const bool known = there != unknown && here != unknown;
    std::string why = firstDifference(f.identity, now, known ? "" : hash);
    if (why.empty() && !known && (file == unknown || file != programFile()))      // two unknown values are not equal
        why = hash + " is " + there + " in the checkpoint, and " + here + " now. Then only the same program file can continue it, and its SHA-256 is another one or not known";
    if (!why.empty()) refuse("identity", why + ". Continue with the program that wrote it: commit " + commit + ", state " + state + ", sources " + there + "; this program has the sources " + here +
        (state == "modified" ? ". The sources had changes, so the commit alone is not enough" : ""));
    why = firstDifference(f.configuration, configurationText(c));
    if (!why.empty()) refuse("configuration", why + ". Only these options may differ in a resume: --max-steps, --seconds, --report, --checkpoint, --priority, --audit, --dir, --screen");
}

// ---- meaning -------------------------------------------------------------------------------------

// Temperature of a group that begins `done` proposals after its cooling cycle. The search and the check of a stored group use this one
// function, never a copy that the compiler could translate in another way.
#ifdef _MSC_VER
__declspec(noinline)
#else
__attribute__((noinline))
#endif
inline float temperature(const Config& c, u64 done) {
    const double share = c.stall ? std::min(1.0, double(done) / c.stall) : 1.0;
    return (float)(c.t0 * std::pow(c.t1 / c.t0, share));
}

// The acceptance table: -ln((i + 1/2) / 4096). Every worker and the fingerprint take it from here.
#ifdef _MSC_VER
__declspec(noinline)
#else
__attribute__((noinline))
#endif
inline std::vector<float> acceptanceTable() {
    std::vector<float> x(4096);
    for (int i = 0; i < 4096; ++i) x[i] = (float)-std::log((i + 0.5) / 4096);
    return x;
}

// SHA-256 of the acceptance table and of the temperature of every group start: 0, 1024, 2048, ... steps after the cycle, up to --stall,
// at most LONGEST of them (N4-04-09). A group always begins at one of them. Without annealing: zeros. Computed once for each start.
inline std::array<u8, 32> numerics(const Config& c) {
    if (c.algo != "sa") return {};
    static std::mutex mu;
    static std::map<std::tuple<double, double, u64>, std::array<u8, 32>> known;
    const std::lock_guard<std::mutex> l(mu);
    const auto [x, added] = known.try_emplace({c.t0, c.t1, c.stall});
    if (added) {
        std::vector<float> all = acceptanceTable();
        const u64 starts = c.stall ? std::min(c.stall / GROUP + 1, LONGEST) : 1;
        for (u64 n = 0; n < starts; ++n) all.push_back(temperature(c, n * GROUP));
        x->second = rawHash(std::string((const char*)all.data(), all.size() * sizeof(float)));
    }
    return x->second;
}
inline void sameNumbers(const File& f, const Config& c) {
    if (f.state.numerics == numerics(c)) return;
    if (c.algo != "sa") refuse("numerics", "not zero without annealing");
    refuse("numerics", "log or pow give other numbers here than in the session that saved this state, so annealing would make other moves. Library then: " + valueOf(f.session, "math_library") +
        ", now: " + mathLibrary() + ". Continue on the computer, with the system and the program that saved it");
}

inline Cover coverOf(const u8* rows, size_t n, int k, int stride) {
    Cover c;
    for (size_t i = 0; i < n; ++i) c.emplace_back(rows + i * stride, rows + i * stride + k);
    return c;
}
inline i64 countUncovered(const Cover& c, const Config& g) {      // the direct check that is also used before a covering is written
#ifdef OPT_FASTCHECK
    return bitsetUncovered(c, g.v, g.k, g.t);
#else
    return naiveUncovered(c, g.v, g.k, g.t);
#endif
}
// A mark for every uncovered t-set, by its number in State: ordered by the last point, then the one before it, then the first.
inline std::vector<char> uncoveredSets(const Cover& c, int v, int t, size_t sets) {
    const size_t W = (c.size() + 63) / 64;
    std::vector<u64> inc((size_t)v * W, 0), pair(W);
    for (size_t i = 0; i < c.size(); ++i) for (u8 p : c[i]) inc[p * W + (i >> 6)] |= 1ull << (i & 63);
    std::vector<char> mark(sets, 0);
    size_t r = 0;
    auto meet = [&](const u64* a, const u64* b) { u64 x = 0; for (size_t w = 0; w < W; ++w) x |= a[w] & b[w]; return x != 0; };
    for (int z = 0; z < v; ++z) for (int y = 0; y < z; ++y) {
        if (t == 2) { mark[r++] = !meet(&inc[(size_t)y * W], &inc[(size_t)z * W]); continue; }
        for (size_t w = 0; w < W; ++w) pair[w] = inc[(size_t)y * W + w] & inc[(size_t)z * W + w];
        for (int x = 0; x < y; ++x) mark[r++] = !meet(&inc[(size_t)x * W], pair.data());
    }
    return mark;
}

// Section 1.4 of the specification. cap: from the options and the starting files. Throws at the first rule that is broken.
inline void check(const Stored& s, const Config& c, int id, int cap) {
    const Limits limit = limitsOf(c, cap);
    const Rule rule = Rule::of(c, id);
    const bool annealing = c.algo == "sa", open = !s.unc.empty();
    const u64 sets = limit.sets;
    auto need = [](bool good, const char* field, const char* reason) { if (!good) refuse(field, reason); };
    auto from = [&](const char* field, i64 x, i64 low, i64 high) { if (x < low || x > high) refuse(field, std::to_string(x) + " is not between " + std::to_string(low) + " and " + std::to_string(high)); };
    auto upTo = [&](const char* field, u64 x, u64 high) { if (x > high) refuse(field, std::to_string(x) + " is above " + std::to_string(high)); };
    auto rising = [&](const std::vector<u8>& rows, bool distinct) {      // blocks of k points, each rising and below v; distinct: in rising order, none twice
        if (rows.size() % c.k) return false;
        for (size_t i = 0; i < rows.size(); ++i) if (rows[i] >= c.v || (i % c.k && rows[i] <= rows[i - 1])) return false;
        for (size_t i = c.k; distinct && i < rows.size(); i += c.k) if (std::memcmp(&rows[i - c.k], &rows[i], c.k) >= 0) return false;
        return true;
    };
    auto blocks = [&](const std::vector<u8>& rows) { return coverOf(rows.data(), rows.size() / c.k, c.k, c.k); };

    from("worker", s.worker, id, id);
    need(s.sessions >= 1, "sessions", "0 sessions");
    need(s.sessions < ~0u, "sessions", "the counter is at its end, another session cannot be counted");
    from("cap", s.cap, cap, cap);
    from("b", s.b, 1, cap);
    need(s.rng.s[0] || s.rng.s[1] || s.rng.s[2] || s.rng.s[3], "rng", "all zero");
    upTo("lastImprove", s.lastImprove, s.step); upTo("cycle", s.cycle, s.step); upTo("attemptStart", s.attemptStart, s.step); upTo("phaseSwitchStep", s.phaseSwitchStep, s.step);
    need(s.lastImprove >= s.cycle, "lastImprove", "before the cycle");
    upTo("accepted", s.accepted, s.step);
    need(s.overallSize >= c.target, "overallSize", "below the target");
    need(std::isfinite(s.usedSeconds) && s.usedSeconds >= 0, "usedSeconds", "not a time");
    from("aim", s.aim, 0, cap); from("best", s.best, 0, (i64)sets); from("overallSize", s.overallSize, 1, cap); from("overall", s.overall, 0, (i64)sets);

    // blocks, uncovered sets, weights, closed moves, ages
    need(s.pts.size() == limit.of("pts"), "pts", "another length");
    for (int i = 0; i < cap; ++i) for (int j = 0; j < MAXK; ++j) {
        const u8 *p = &s.pts[(size_t)i * MAXK];
        need(i < s.b && j < c.k ? p[j] < c.v && (!j || p[j] > p[j - 1]) : p[j] == 0, "pts", "a row is not a block, or an unused place is not 0");
    }
    std::vector<char> mark = uncoveredSets(coverOf(s.pts.data(), s.b, c.k, MAXK), c.v, c.t, sets);
    for (u32 u : s.unc) { need(u < sets && mark[u], "unc", "a set is covered, listed twice or not a set"); mark[u] = 0; }
    need(std::find(mark.begin(), mark.end(), 1) == mark.end(), "unc", "an uncovered set is missing");
    need(s.weights.size() == sets, "weights", "another length");
    for (i32 w : s.weights) need(w >= c.w0 && w < rule.wcap && (w == c.w0 || (rule.weights && !annealing)), "weights", "a weight that the options do not permit");
    need(s.tabu.size() == limit.of("tabu"), "tabu", "another length");
    for (size_t i = 0; i < s.tabu.size(); ++i) need(s.tabu[i] <= (annealing || i >= (size_t)s.b * limit.stride ? 0 : s.step + (u64)c.tenure + 3), "tabu", "closed for too long, or in an unused row");
    need(s.stamp.size() == limit.of("stamp"), "stamp", "another length");
    for (u64 x : s.stamp) need(x <= (c.tieAge ? s.step : 0), "stamp", "after the present step, or without --tie-age");

    // the best state, the coverings, the frozen blocks
    need(s.bestPts.size() == (size_t)s.b * c.k && rising(s.bestPts, false), "bestPts", "not as many blocks as now");
    need(countUncovered(blocks(s.bestPts), c) == s.best, "bestPts", "another number of uncovered sets than best");
    for (int i = 0; s.best == 0 && i < s.b; ++i) need(std::memcmp(&s.bestPts[(size_t)i * c.k], &s.pts[(size_t)i * MAXK], c.k) == 0, "bestPts", "best is 0, but these are not the present blocks");
    need(s.solved == NONE || (s.solved >= 1 && s.solved <= cap), "solved", "not a number of blocks");
    need(s.eliteCover.size() == (s.solved == NONE ? 0 : (size_t)s.solved * c.k) && rising(s.eliteCover, true), "eliteCover", "not `solved` different blocks");
    need(s.eliteCover.empty() || countUncovered(blocks(s.eliteCover), c) == 0, "eliteCover", "not a covering");
    need(s.eliteHash == (s.eliteCover.empty() ? std::array<u8, 32>{} : rawHash(coverText(blocks(s.eliteCover)))), "eliteHash", "another covering");
    need(s.lineage.empty() || (s.lineage.size() == (size_t)(s.aim + 1) * c.k && rising(s.lineage, true)), "lineage", "not aim + 1 different blocks");
    need(s.lineage.empty() || countUncovered(blocks(s.lineage), c) == 0, "lineage", "not a covering");
    need(s.lineage.empty() || (s.solved != NONE && s.eliteCover.size() <= s.lineage.size()), "lineage", "a covering, but none is recorded as the smallest one, or a larger one is");
    need(s.frozenMasks.empty() || c.freeze > 0, "frozenMasks", "frozen blocks without --freeze");
    for (size_t i = 0; i < s.frozenMasks.size(); ++i) {
        const Mask& m = s.frozenMasks[i];
        int points = 0;
        for (int p = 0; p < MAXV; ++p) { need(!m.has(p) || p < c.v, "frozenMasks", "a point that does not exist"); points += m.has(p); }
        need(points == c.k && (!i || s.frozenMasks[i - 1] < m), "frozenMasks", "not different blocks in rising order");
    }
    need(s.frozen.size() == limit.of("frozen"), "frozen", "another length");
    int places = 0;
    for (size_t i = 0; i < s.frozen.size() * 64; ++i) {
        if (!(s.frozen[i >> 6] >> (i & 63) & 1)) continue;
        need(i < (size_t)s.b, "frozen", "a place without a block");
        Mask m;
        for (int j = 0; j < c.k; ++j) m.set(s.pts[i * MAXK + j]);
        need(std::binary_search(s.frozenMasks.begin(), s.frozenMasks.end(), m), "frozen", "a place whose block is not in frozenMasks");
        ++places;
    }
    need(places < s.b || (annealing && c.kick == 0), "frozen", "no free place");
    from("frozenStalls", s.frozenStalls, 0, c.freezeStalls);

    if (open) {
        need(s.aim == s.b && s.aim >= c.target, "aim", "not the number of blocks, or below the target");
        need(s.solved == NONE || s.solved > c.target, "solved", "the target was reached, but the search is open");
        need(s.best >= 1, "best", "0 with uncovered sets");
        need(s.overall >= 1, "overall", "0 with uncovered sets");
        need(s.overallSize <= s.aim, "overallSize", "above aim");
        need(s.overallSize < s.aim || s.overall <= s.best, "overall", "above best");
    }
    need(s.useWeights == (u8)rule.weights, "useWeights", "not the rule of this worker");
    need(s.localMin == (u8)rule.localMin, "localMin", "not the rule of this worker");
    need(s.wcap == rule.wcap, "wcap", "not the rule of this worker");
    need(s.forgetEps == rule.forget, "forgetEps", "not the rule of this worker");
    need(s.delta >= 1 && s.delta < 4096 && (rule.forget >= 0 || s.delta == 1), "delta", "not between 1 and 4096, or without forgetting");
    from("uRef", s.uRef, 0, (i64)sets);
    need(s.nwPhase == 0 || (s.nwPhase == 1 && (c.nwUntilUnc >= 0 || c.nwUntilStall > 0)), "nwPhase", "the options have no first phase");
    need(!s.nwPhase || s.phaseSwitchStep == 0, "phaseSwitchStep", "the first phase has not ended");
    from("groupLeft", s.groupLeft, 0, annealing && open ? GROUP - 1 : 0);
    if (s.groupLeft) {      // the group began at this step, after the beginning of the cycle
        const u64 made = (u64)(GROUP - s.groupLeft);
        need(made <= s.step && s.step - made >= s.cycle, "groupLeft", "the group would have begun before the cycle");
        need(std::bit_cast<u32>(s.groupTemperature) == std::bit_cast<u32>(temperature(c, s.step - made - s.cycle)), "groupTemperature", "not the temperature of this group");
    } else need(std::bit_cast<u32>(s.groupTemperature) == 0, "groupTemperature", "a temperature without an open group");
    if (annealing && open) {      // every group begins a multiple of GROUP steps after the cycle, and before --stall (N4-04-12)
        const u64 made = s.groupLeft ? (u64)(GROUP - s.groupLeft) : 0, begin = s.step - s.cycle - made;      // not negative: see above
        need(begin % GROUP == 0, "groupLeft", "no group begins at this place");
        need(!c.stall || begin < c.stall, "cycle", "--stall steps have passed without a restart");
    }
    need(annealing ? s.uncN <= s.step && s.uncN >= s.step / GROUP + (s.step % GROUP != 0) : s.uncN == s.step, "uncN", annealing ? "not possible: there is one sample for each group" : "another number of samples than moves");
    if (s.uncN <= ~0ull / sets)      // otherwise the sum itself can have passed 2^64
        need(s.uncSum >= s.uncN && s.uncSum <= s.uncN * sets, "uncSum", "not possible for this number of samples: each one has between 1 and all sets");
}

// ---- files of older programs ---------------------------------------------------------------------

inline bool isStateName(std::string n) {      // worker_<n>.ckpt, with .previous, .other or .other_2 to .other_9
#ifdef _WIN32
    for (char& x : n) if (x >= 'A' && x <= 'Z') x += 'a' - 'A';      // the same name for the system (N4-04-08)
#endif
    if (n.compare(0, 7, "worker_") != 0) return false;
    size_t a = 7;
    while (a < n.size() && n[a] >= '0' && n[a] <= '9') ++a;
    if (a == 7 || n.compare(a, 5, ".ckpt") != 0) return false;
    const std::string end = n.substr(a + 5);
    return end.empty() || end == ".previous" || end == ".other" || (end.size() == 8 && end.compare(0, 7, ".other_") == 0 && end[7] >= '2' && end[7] <= '9');
}
// Before anything is written, also the lock and the log: no symbolic link and no old file in the folder. A link can lead to another file
// of the run (N4-04-10). Other reparse points of Windows are normal files, for example in cloud folders. The folder itself may be reached
// through a link. A folder that cannot be listed completely is refused. A file that cannot be read is not judged here.
inline void refuseLinksAndOldFiles(const std::filesystem::path& folder) {
    std::error_code e;
    if (const auto s = std::filesystem::status(folder, e); s.type() == std::filesystem::file_type::not_found) return;
    else if (s.type() != std::filesystem::file_type::directory && s.type() != std::filesystem::file_type::none && s.type() != std::filesystem::file_type::unknown)
        throw std::runtime_error("--dir: " + utf8(folder) + " exists and is not a folder. Give the name of a new folder. Nothing was changed");
    e.clear();
    std::filesystem::directory_iterator i(folder, e);
    for (const std::filesystem::directory_iterator end; !e && i != end; i.increment(e)) {
        std::string name;
        try { name = utf8(i->path().filename()); } catch (const std::exception&) {}      // not a name of this program
        std::error_code e2;
        if (std::filesystem::is_symlink(i->symlink_status(e2)))
            throw std::runtime_error((name.empty() ? "an entry with an invalid name in " + utf8(folder) : utf8(i->path())) + " is a symbolic link. A run folder must not hold one, because a file behind it could be lost. Nothing was changed");
        if (!isStateName(name) || !i->is_regular_file(e2)) continue;
        FILE* f = openFile(i->path(), "rb");
        if (!f) continue;
        char first[8] = {};
        const bool old = std::fread(first, 1, 8, f) == 8 && std::memcmp(first, OLD_MAGIC, 8) == 0;
        std::fclose(f);
        if (old) throw std::runtime_error(utf8(i->path()) + " has the old format COVCKP06, which this program does not read. Continue it with the program that wrote it, with the same variant and options. "
            "For files of stage 6 this is commit 6957974 of covering-search. log.jsonl of the folder can name the program. Nothing was changed");
    }
    if (e) throw std::runtime_error("cannot list all files of the folder " + utf8(folder) + ": " + validUtf8(e.message()) + " (" + std::to_string(e.value()) + "). It could hold files of the old format COVCKP06. Nothing was changed");
}
// A new start never writes into the log of another run. In doubt the log exists.
inline void refuseOldLog(const std::filesystem::path& folder) {
    const std::filesystem::path p = folder / "log.jsonl";
    std::error_code e;
    if (std::filesystem::symlink_status(p, e).type() == std::filesystem::file_type::not_found) return;
    throw std::runtime_error(utf8(p) + " exists, so the folder belongs to another run. Use another folder, or --resume 1 to continue that run. Nothing was changed");
}

}  // namespace checkpoint
