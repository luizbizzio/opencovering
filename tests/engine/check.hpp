// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Luiz Bizzio
// Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
// Common parts of the engine tests: error output without windows, an own recount of the blocks, and the result lines.
//
// Every program is started as   <program> <IN> <OUT> [...]   by tests/regression/run_tests.py.
// <IN> holds the starting files, <OUT> is an existing empty folder. Results are JSON lines on the standard output.
// No program deletes or overwrites a file. None contains a descent to fewer blocks.
#pragma once
#include "../../src/worker.hpp"
#include <array>
#include <exception>
#ifdef _MSC_VER
#include <crtdbg.h>
#include <process.h>
#endif

namespace test {

// Exit codes. 0: the test ended, no difference. LIBRARY_CHECK: invalid argument to a function of the C library.
constexpr int HAS_DIFFERENCE = 1, USAGE = 2, BELOW_LOWEST = 4, LIBRARY_CHECK = 97, TERMINATED = 98, SYSTEM_ERROR = 99;

// ---- no window may open ----------------------------------------------------------------------

[[noreturn]] inline void leave(int code) {
    std::fflush(stdout);
    std::fflush(stderr);
#ifdef _MSC_VER
    _exit(code);
#else
    std::_Exit(code);
#endif
}

#ifdef _MSC_VER
inline void __cdecl onInvalidParameter(const wchar_t* expression, const wchar_t*, const wchar_t*, unsigned, uintptr_t) {
    std::fprintf(stderr, "LIBRARY CHECK: %ls\n", expression ? expression : L"no details");
    leave(LIBRARY_CHECK);
}
inline LONG WINAPI onSystemError(EXCEPTION_POINTERS* e) {
    std::fprintf(stderr, "SYSTEM ERROR: code %08lx\n", e->ExceptionRecord->ExceptionCode);
    leave(SYSTEM_ERROR);
}
#endif

[[noreturn]] inline void onTerminate() {
    try { if (auto e = std::current_exception()) std::rethrow_exception(e); }
    catch (const std::exception& e) { std::fprintf(stderr, "TERMINATED: %s\n", e.what()); leave(TERMINATED); }
    catch (...) {}
    std::fprintf(stderr, "TERMINATED: no standard exception\n");
    leave(TERMINATED);
}

// First statement of every main(). Messages of the C++ library, of assertions and of abort() go to the error output.
inline void quiet() {
    std::set_terminate(onTerminate);
#ifdef _MSC_VER
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    ULONG reserve = 65536;                       // so that a stack overflow can still be reported
    SetThreadStackGuarantee(&reserve);
    SetUnhandledExceptionFilter(onSystemError);
    _set_error_mode(_OUT_TO_STDERR);
    _set_abort_behavior(_WRITE_ABORT_MSG, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    _set_invalid_parameter_handler(onInvalidParameter);
#ifdef _DEBUG
    for (int kind : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
        _CrtSetReportMode(kind, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(kind, _CRTDBG_FILE_STDERR);
    }
#endif
#endif
}

// ---- result lines ----------------------------------------------------------------------------

inline void line(const std::string& text) {
    std::printf("%s\n", text.c_str());
    std::fflush(stdout);
}

struct Line {   // {"test":"U1","moves":2000,...}
    std::string s = "{";
    Line& put(const char* name, const std::string& raw) { s += std::string(s.size() > 1 ? "," : "") + "\"" + name + "\":" + raw; return *this; }
    Line& text(const char* name, const std::string& x) { return put(name, jsonStr(x)); }
    Line& number(const char* name, i64 x) { return put(name, std::to_string(x)); }
    void print() { line(s + "}"); }
};

// Counts differences and keeps the text of the first one.
struct Differences {
    i64 n = 0;
    std::string first;
    void add(const std::string& what) { if (!n++) first = what; }
    void expect(bool good, const std::string& what) { if (!good) add(what); }
};

// ---- own recount -----------------------------------------------------------------------------

// Counts from the list of blocks only. Its order of the t-sets is lexicographic, another one than that of the engine.
template <int T>
struct Recount {
    int v;
    std::vector<u32> start;       // T = 3: first index of the triples (a, b, .); T = 2: of the pairs (a, .)
    std::vector<u16> n;           // number of blocks that contain each t-set
    std::vector<u16> owner;       // the last of them; the only one if n is 1
    std::vector<u32> slot;        // number of a t-set in the engine -> own index
    i64 uncovered = 0;

    explicit Recount(int v_) : v(v_) {
        u32 next = 0;
        if constexpr (T == 3) {
            start.assign((size_t)v * v, 0);
            for (int a = 0; a < v; ++a) for (int b = a + 1; b < v; ++b) { start[(size_t)a * v + b] = next; next += (u32)(v - b - 1); }
        } else {
            start.assign(v, 0);
            for (int a = 0; a < v; ++a) { start[a] = next; next += (u32)(v - a - 1); }
        }
        n.assign(next, 0);
        owner.assign(next, 0);
    }
    u32 at(int a, int b, int c) const {          // a < b < c; c is not used for T = 2
        if constexpr (T == 3) return start[(size_t)a * v + b] + (u32)(c - b - 1);
        else return start[a] + (u32)(b - a - 1);
    }
    template <class F>
    void each(const Block& p, F&& f) const {     // f(index, a, b, c) for every t-set of a sorted block; c is -1 for T = 2
        const int k = (int)p.size();
        for (int x = 0; x < k; ++x) for (int y = x + 1; y < k; ++y) {
            if constexpr (T == 3) { for (int z = y + 1; z < k; ++z) f(at(p[x], p[y], p[z]), p[x], p[y], p[z]); }
            else f(at(p[x], p[y], 0), p[x], p[y], -1);
        }
    }
    void count(const Cover& blocks) {
        std::fill(n.begin(), n.end(), (u16)0);
        for (size_t i = 0; i < blocks.size(); ++i) {
            const Block& p = blocks[i];
            for (size_t j = 0; j < p.size(); ++j) if (p[j] >= v || (j && p[j] <= p[j - 1])) throw std::runtime_error("own recount: a block is not sorted or has a wrong point");
            each(p, [&](u32 x, int, int, int) { ++n[x]; owner[x] = (u16)i; });
        }
        uncovered = std::count(n.begin(), n.end(), (u16)0);
    }
    // The table of t-sets of the engine must name every t-set exactly once.
    void attach(const State<T>& s) {
        if (s.v != v || s.ncells != n.size()) throw std::runtime_error("own recount: the engine has another number of t-sets");
        slot.assign(n.size(), 0);
        std::vector<char> seen(n.size(), 0);
        for (u32 r = 0; r < s.ncells; ++r) {
            const u8* x = &s.tp[(size_t)r * 4];
            if (!(x[0] < x[1] && x[T - 2] < x[T - 1] && x[T - 1] < v)) throw std::runtime_error("own recount: a t-set of the engine is not sorted");
            slot[r] = at(x[0], x[1], T == 3 ? x[2] : 0);
            if (seen[slot[r]]++) throw std::runtime_error("own recount: the engine names a t-set twice");
        }
    }
    void weights(const State<T>& s, std::vector<i32>& w) const {
        w.resize(n.size());
        for (u32 r = 0; r < s.ncells; ++r) w[slot[r]] = s.cell[r].w;
    }
    i64 weighted(const std::vector<i32>& w) const {   // weighted sum of the uncovered sets
        i64 z = 0;
        for (size_t x = 0; x < n.size(); ++x) if (!n[x]) z += w[x];
        return z;
    }
    int privateCount(const Block& p) const { int z = 0; each(p, [&](u32 x, int, int, int) { z += n[x] == 1; }); return z; }

    // Counts, uncovered list and loss table of the engine against a new count of its blocks. Needs attach().
    void compare(const State<T>& s, Differences& d, const std::string& where) {
        const Cover blocks = s.blocks();
        count(blocks);
        if (uncovered != (i64)s.unc.size()) d.add(where + ": number of uncovered sets");
        std::vector<char> listed(n.size(), 0);
        for (u32 r : s.unc) { if (n[slot[r]] || listed[slot[r]]) d.add(where + ": wrong entry in the uncovered list"); listed[slot[r]] = 1; }
        for (u32 r = 0; r < s.ncells; ++r) if (s.cell[r].cnt != n[slot[r]]) d.add(where + ": number of blocks of a set");
        std::vector<i32> w;
        weights(s, w);
        std::vector<i64> loss(blocks.size() * v, 0);
        for (size_t i = 0; i < blocks.size(); ++i) each(blocks[i], [&](u32 x, int a, int b, int c) {
            if (n[x] != 1) return;
            loss[i * v + a] += w[x];
            loss[i * v + b] += w[x];
            if (c >= 0) loss[i * v + c] += w[x];
        });
        for (int i = 0; i < s.b; ++i) for (int p = 0; p < v; ++p) if (s.lossRow(i)[p] != loss[(size_t)i * v + p]) d.add(where + ": loss table");
    }
};

// ---- cells -----------------------------------------------------------------------------------

// `lowest` is the lowest authorized target of the N3 protocol, section 3. No test may use fewer blocks.
struct TestCell { const char* name; int v, k, t, lowest; const char* file; };
constexpr TestCell C57{"57_13_3", 57, 13, 3, 136, "seed_57_13.txt"};
constexpr TestCell C65{"65_17_3", 65, 17, 3, 83, "seed_65_17.txt"};
constexpr TestCell C26{"26_6_3", 26, 6, 3, 130, nullptr};
constexpr TestCell C13{"13_4_2", 13, 4, 2, 13, nullptr};

// Options of a state with a fixed number of blocks. The weight rule is the default of the command line, not that of Config.
inline Config fixedSize(const TestCell& c, int blocks, const fs::path& in) {
    if (blocks < c.lowest) throw std::runtime_error("test: fewer blocks than the lowest authorized target");
    Config g;
    g.v = c.v; g.k = c.k; g.t = c.t; g.start = blocks; g.target = c.lowest; g.seed = 1;
    g.wcap = 8; g.localMin = true;
    g.init = c.file ? "child" : "random";
    if (c.file) g.children.push_back(readCover((in / c.file).string(), c.v, c.k));
    return g;
}

inline void writeNew(const fs::path& path, const std::string& data) {   // an existing file is an error
    FILE* f = std::fopen(path.string().c_str(), "wbx");
    if (!f) throw std::runtime_error("cannot create " + path.filename().string());
    const bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
    if (std::fclose(f) != 0 || !ok) throw std::runtime_error("short write to " + path.filename().string());
}

// A complete state is kept in a new folder. run_tests.py checks the file with two programs.
template <int T>
void keepCovering(const State<T>& s, const TestCell& c, const fs::path& out, const std::string& folder) {
    Cover blocks = s.blocks();
    std::sort(blocks.begin(), blocks.end());
    blocks.erase(std::unique(blocks.begin(), blocks.end()), blocks.end());
    Recount<T> own(c.v);
    own.count(blocks);
    if (own.uncovered) throw std::runtime_error("the engine calls a state complete, but the own recount does not");
    if (!fs::create_directory(out / folder)) throw std::runtime_error("folder exists: " + folder);
    writeNew(out / folder / ("cover_" + std::to_string(c.v) + "_" + std::to_string(c.k) + "_" + std::to_string(c.t) + "_" + std::to_string(blocks.size()) + ".txt"), coverText(blocks));
    if ((int)blocks.size() < c.lowest) {
        std::fprintf(stderr, "COVERING BELOW THE LOWEST AUTHORIZED TARGET: %s, %zu blocks, kept in %s\n", c.name, blocks.size(), folder.c_str());
        leave(BELOW_LOWEST);
    }
}

inline const char* variant() {
#ifdef OPT_EVAL
    return "optimized";
#else
    return "plain";
#endif
}

// Runs the body and turns its result into an exit code. body(<IN>, <OUT>) is true if there was a difference.
template <class F>
int run(int argc, char** argv, int expected, const char* usage, F&& body) {
    quiet();
    if (argc != expected || !fs::is_directory(argv[1]) || !fs::is_directory(argv[2])) { std::fprintf(stderr, "usage: %s\n", usage); return USAGE; }
    try { return body(fs::path(argv[1]), fs::path(argv[2])) ? HAS_DIFFERENCE : 0; }
    catch (const std::exception& e) { std::fprintf(stderr, "TERMINATED: %s\n", e.what()); return TERMINATED; }
}

}  // namespace test
