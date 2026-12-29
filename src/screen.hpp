// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Luiz Bizzio
// Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
// The live screen of `search` and `bench` (docs/TERMINAL_SCREEN.md). Only the main thread uses this file.
//
// The workers write their numbers into live::Board and their messages into live::Notes. Screen reads them about once a second, builds the
// whole frame as one text and writes it at once: no flicker, and a slow terminal makes only the main thread wait. Without a terminal, or with
// --screen plain, nothing here is drawn, and the output is that of version 0.1.0.
#pragma once
#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <string>
#include <vector>
#include "worker.hpp"
#ifdef _WIN32
#include <io.h>
#else
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace screen {

// The Schönheim bound, exactly, with whole numbers: L(v,k,1) = ceil(v/k), L(v,k,t) = ceil(v/k * L(v-1,k-1,t-1)).
inline long long schonheim(long long v, long long k, int t) {
    if (t <= 0) return 1;
    const long long inner = schonheim(v - 1, k - 1, t - 1);
    return (v * inner + k - 1) / k;
}

// "1:02:03" for seconds, never negative.
inline std::string hms(double seconds) {
    const long long s = seconds > 0 ? (long long)seconds : 0;
    char b[32];
    std::snprintf(b, sizeof b, "%lld:%02lld:%02lld", s / 3600, s / 60 % 60, s % 60);
    return b;
}

// A time for people: "0.94 s" and "12.4 s" below a minute, else "1:02:03".
inline std::string dur(double seconds) {
    if (seconds < 0) seconds = 0;
    char b[32];
    if (seconds < 10) std::snprintf(b, sizeof b, "%.2f s", seconds);
    else if (seconds < 60) std::snprintf(b, sizeof b, "%.1f s", seconds);
    else return hms(seconds);
    return b;
}

// "41.2 M", "812 k", "95" for a rate.
inline std::string rate(double x) {
    char b[32];
    if (x >= 1e9) std::snprintf(b, sizeof b, "%.2f G", x / 1e9);
    else if (x >= 1e6) std::snprintf(b, sizeof b, "%.2f M", x / 1e6);
    else if (x >= 1e3) std::snprintf(b, sizeof b, "%.1f k", x / 1e3);
    else std::snprintf(b, sizeof b, "%.0f", x);
    return b;
}

inline std::string localTime() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char b[16];
    std::strftime(b, sizeof b, "%H:%M:%S", &tm);
    return b;
}

// The weight rule of a worker in the words of --portfolio.
inline std::string ruleName(const Config& c, int i) {
    if (c.algo == "sa") return "sa";
    if (!c.portfolio.empty()) return c.portfolio[(size_t)i % c.portfolio.size()];
    const Rule r = Rule::of(c, i);
    if (!r.weights) return "nw";
    if (r.wcap >= 1 << 20) return r.localMin ? "u1" : "u0";
    return "c" + std::to_string(r.wcap);
}

// Is the output a terminal? Then the long JSON lines are left out after a live screen: they stay in log.jsonl.
inline bool stdoutIsTerminal() {
#ifdef _WIN32
    return _isatty(_fileno(stdout)) != 0;
#else
    return isatty(STDOUT_FILENO) != 0;
#endif
}

// The folder of the running program, or empty.
inline fs::path programFolder() {
#ifdef _WIN32
    std::wstring name(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, name.data(), (DWORD)name.size());
    if (n == 0 || n >= name.size()) return {};
    name.resize(n);
    return fs::path(name).parent_path();
#else
    std::error_code ec;
    const fs::path p = fs::read_symlink("/proc/self/exe", ec);
    return ec ? fs::path() : p.parent_path();
#endif
}

// The block after a search that reached its target, on a terminal only: into a file or a pipe the last line stays the JSON result.
// The verifiers are named with their full path if they are in verification/ beside the program (the release files), beside it, or in
// ../tests/verification, else by their path in the repository. at: seconds of this session when the target was reached, or -1.
inline std::string targetBlock(const Config& cfg, int blocks, const fs::path& file, double at, bool colour) {
    const fs::path here = programFolder();
    bool inRepository = false;
    const auto where = [&](const std::string& name) {
        std::error_code ec;
        if (!here.empty()) for (const fs::path& p : {here / "verification" / name, here / name, here.parent_path() / "tests" / "verification" / name})      // release files, then a build
            if (fs::is_regular_file(p, ec)) return utf8(fs::absolute(p, ec));
        inRepository = true;
        return "tests/verification/" + name;
    };
    std::error_code ec;
    const std::string f = file.empty() ? "" : utf8(fs::absolute(file, ec));
    const std::string q = "\"" + f + "\"", vk = std::to_string(cfg.v) + " " + std::to_string(cfg.k);
#ifdef _WIN32
    const std::string py = "python";
#else
    const std::string py = "python3";      // many Linux systems have no command python
#endif
    char b[160];
    std::snprintf(b, sizeof b, "TARGET REACHED: C(%d,%d,%d) with %d blocks, %s", cfg.v, cfg.k, cfg.t, blocks, at >= 0 ? ("in " + dur(at)).c_str() : "in an earlier session");
    std::string s = std::string("\n") + (colour ? "\x1b[1;32m" : "") + b + (colour ? "\x1b[22m" : "") + "\n";
    s += "covering   " + (f.empty() ? std::string("no file: see the messages above") : f) + "\n";
    if (!f.empty()) {
        s += "check it   " + py + " -I -B \"" + where("verify.py") + "\" " + vk + " " + std::to_string(cfg.t) + " " + q + " --blocks " + std::to_string(blocks) + "\n";
        if (cfg.t == 3) s += "           " + py + " -I -B \"" + where("check_pairs.py") + "\" " + vk + " " + q + "\n";
        if (cfg.t == 2) s += "           " + py + " -I -B \"" + where("check_t2.py") + "\" " + vk + " " + q + "\n";
        if (inRepository) s += "           (the verifiers: these paths in the OpenCovering repository)\n";
    }
    s += "next       compare it with coveringrepository.com before you call it a record\n";
    return s + (colour ? "\x1b[39m" : "");
}

// The terminal: can it draw, how large is it, does it take UTF-8 and colour. Restores everything it changed.
class Terminal {
public:
    bool tty = false, vt = false, utf8 = false, colour = false;
    // wanted: the screen may be drawn. If not, nothing is changed and only the facts are read.
    Terminal(bool force, bool wanted) {
        const char* term = std::getenv("TERM");
        const char* nc = std::getenv("NO_COLOR");
        const bool dumb = term && std::string(term) == "dumb";
#ifdef _WIN32
        tty = _isatty(_fileno(stdout)) != 0;
        out = GetStdHandle(STD_OUTPUT_HANDLE);
        if (wanted && tty && out != INVALID_HANDLE_VALUE && GetConsoleMode(out, &oldMode)) {
            haveMode = true;
            vt = SetConsoleMode(out, oldMode | ENABLE_VIRTUAL_TERMINAL_PROCESSING | ENABLE_PROCESSED_OUTPUT) != 0;
            oldCp = GetConsoleOutputCP();
            utf8 = SetConsoleOutputCP(CP_UTF8) != 0;
            haveCp = utf8;
        }
#else
        tty = isatty(STDOUT_FILENO) != 0;
        vt = tty && !dumb;
        const char* l = std::getenv("LC_ALL");
        if (!l || !*l) l = std::getenv("LC_CTYPE");
        if (!l || !*l) l = std::getenv("LANG");
        const std::string loc = l ? l : "";
        utf8 = loc.find("UTF-8") != std::string::npos || loc.find("utf8") != std::string::npos || loc.find("UTF8") != std::string::npos;
#endif
        if (dumb) vt = false;
        if (!wanted) vt = false;
        if (force && !vt) { vt = true; utf8 = utf8 || !tty; }      // --screen live into a file: control sequences and UTF-8
        colour = vt && !(nc && *nc);
    }
    ~Terminal() { restore(); }
    // Gives back the console mode and code page. Also when the screen is not used after all.
    void restore() {
#ifdef _WIN32
        if (haveCp) SetConsoleOutputCP(oldCp);
        if (haveMode) SetConsoleMode(out, oldMode);
        haveCp = haveMode = false;
#endif
    }
    Terminal(const Terminal&) = delete;
    Terminal& operator=(const Terminal&) = delete;
    // Columns and rows of the window; 80 x 24 if unknown. COLUMNS and LINES are used for a file.
    void size(int& cols, int& rows) const {
        cols = 80; rows = 24;
#ifdef _WIN32
        CONSOLE_SCREEN_BUFFER_INFO i;
        if (tty && GetConsoleScreenBufferInfo(out, &i)) { cols = i.srWindow.Right - i.srWindow.Left + 1; rows = i.srWindow.Bottom - i.srWindow.Top + 1; return; }
#else
        winsize w{};
        if (tty && ioctl(STDOUT_FILENO, TIOCGWINSZ, &w) == 0 && w.ws_col > 0) { cols = w.ws_col; rows = w.ws_row; return; }
#endif
        if (const char* c = std::getenv("COLUMNS")) cols = std::max(20, std::atoi(c));
        if (const char* r = std::getenv("LINES")) rows = std::max(10, std::atoi(r));
    }
private:
#ifdef _WIN32
    HANDLE out = INVALID_HANDLE_VALUE;
    DWORD oldMode = 0;
    UINT oldCp = 0;
    bool haveMode = false, haveCp = false;
#endif
};

// The live screen. draw() about once a second; finish() at the end, once.
class Screen {
public:
    // The screen is drawn for --screen live, or for auto on a terminal that understands control sequences.
    // command: "search", or the part of bench. note: one more line under the head, or "".
    Screen(const Config& cfg, Shared& sh, std::string command, std::string note = "")
        : cfg(cfg), sh(sh), command(std::move(command)), note(std::move(note)), term(cfg.screen == "live", cfg.screen != "plain") {
        on = cfg.screen != "plain" && term.vt && (term.tty || cfg.screen == "live");
        lower = schonheim(cfg.v, cfg.k, cfg.t);
        if (!on) { term.restore(); return; }
        drawnOnTerminal = term.tty;
        sh.notes.screen = true;
        write("\x1b[?1049h\x1b[?25l");      // the alternate buffer, as top uses it; no cursor
        entered = true;
    }
    ~Screen() { try { finish(); } catch (...) { leave(); } }      // also on the way out of an error: the messages are printed
    Screen(const Screen&) = delete;
    Screen& operator=(const Screen&) = delete;
    bool active() const { return on; }
    // The screen was drawn on a terminal: then the caller prints summary() instead of the JSON result line.
    bool shownOnTerminal() const { return drawnOnTerminal; }
    bool colourOn() const { return term.colour; }

    // A short summary after the screen, for a terminal. reason: stop_reason of the result. steps: moves of all workers in this session.
    std::string summary(const std::string& reason, double seconds, u64 steps) const {
        static const std::pair<const char*, const char*> words[] = {{"target", "target reached"}, {"time", "time limit"}, {"steps", "step limit"},
            {"signal", "stopped by Ctrl+C"}, {"below_lowest_target", "a covering below --lowest-target was found and kept"}, {"mixed", "workers ended for different reasons"},
            {"other_worker", "another worker reached the target"}};
        std::string why = reason;
        for (auto& [a, b] : words) if (reason == a) why = b;
        std::string s = "result           " + why + "\n";
        s += "time             " + dur(seconds) + "\n";
        s += std::string(perSecond()) + "          " + rate(seconds > 0 ? (double)steps / seconds : 0) + " average\n";
        if (bestBlocks < (1 << 30)) s += "best covering    " + std::to_string(bestBlocks) + " blocks" + (bestFile.empty() ? "" : "   " + bestFile) + "\n";
        else if (fewSize >= 0) s += "best covering    none; fewest uncovered sets " + std::to_string(fewUnc) + " at " + std::to_string(fewSize) + " blocks\n";
        else s += "best covering    none\n";
        s += "folder           " + cfg.dir + "   (all numbers: log.jsonl)\n";
        return s;
    }

    // Reads the numbers of the workers, keeps the history of rates and of the fewest uncovered sets, and draws one frame.
    void draw() {
        if (!on) return;
        sample();
        int cols, rows;
        term.size(cols, rows);
        const std::vector<std::string> lines = frame(cols, rows, false);
        std::string out = "\x1b[H";
        for (size_t i = 0; i < lines.size(); ++i) out += lines[i] + "\x1b[K" + (i + 1 < lines.size() ? "\n" : "");
        out += "\x1b[J";
        write(out);
    }

    // The last frame, then the messages of the run as plain lines, so the terminal keeps them. The caller prints the result line after this.
    void finish() {
        if (!on) return;
        on = false;
        sample();
        leave();
        sh.notes.screen = false;      // from now on the messages are printed at once, as without the screen
        int cols, rows;
        term.size(cols, rows);
        std::string out;
        for (const std::string& l : frame(cols, 1 << 20, true)) out += l + "\n";
        std::vector<std::pair<double, std::string>> notes;
        size_t dropped;
        { std::lock_guard<std::mutex> l(sh.notes.mu); notes.assign(sh.notes.all.begin(), sh.notes.all.end()); dropped = sh.notes.dropped; }
        const size_t shown = std::min<size_t>(5, notes.size()), more = dropped + notes.size() - shown;
        if (more) out += std::to_string(more) + (more == 1 ? " earlier message is" : " earlier messages are") + " not shown here; log.jsonl has the events of the run\n";
        for (size_t i = notes.size() - shown; i < notes.size(); ++i) out += notes[i].second + "\n";
        write(out);
    }

private:
    struct Row { u64 steps, size, uncovered, best, covering, smallestSize, fewestThere, restarts; };
    const Config& cfg;
    Shared& sh;
    std::string command, note;
    // In annealing a step is a proposal, and most proposals are refused: there the rate is of steps (review of 1.0.0, S14). Same width.
    const char* perSecond() const { return cfg.algo == "sa" ? "steps/s" : "swaps/s"; }
    Terminal term;
    bool on = false, entered = false, drawnOnTerminal = false;
    long long lower = 0;
    std::vector<Row> now;
    std::vector<std::pair<double, std::vector<u64>>> history;      // time, steps of each worker; the last 11 samples
    u64 firstSteps = 0;                                            // steps of all workers at the first sample of this session
    double firstTime = -1;
    long long fewSize = -1, fewUnc = -1;                           // the fewest uncovered sets at the smallest size tried
    int fewWorker = -1;
    double fewSince = -1;                                          // -1: not improved in this session
    std::vector<long long> trend;                                  // fewest uncovered now, at the smallest size, one per sample
    std::string bestFile;
    int bestBlocks = 1 << 30, bestWorker = -1;
    double bestAt = -1;

    void write(const std::string& s) { std::fwrite(s.data(), 1, s.size(), stdout); std::fflush(stdout); }
    void leave() {
        if (!entered) return;
        entered = false;
        write("\x1b[?25h\x1b[?1049l");
    }

    void sample() {
        const double t = sh.elapsed();
        const int n = sh.board ? sh.board->n : 0;
        now.assign(n, Row{});
        std::vector<u64> steps(n);
        const auto get = [](const std::atomic<uint64_t>& a) { return a.load(std::memory_order_relaxed); };
        for (int i = 0; i < n; ++i) {
            const live::Worker& w = sh.board->w[i];
            now[i] = {get(w.steps), get(w.size), get(w.uncovered), get(w.best), get(w.covering), get(w.smallestSize), get(w.fewestThere), get(w.restarts)};
            steps[i] = now[i].steps;
        }
        u64 total = 0;
        for (u64 s : steps) total += s;
        if (firstTime < 0) { firstTime = t; firstSteps = total; }
        history.emplace_back(t, steps);
        while (history.size() > 11 && t - history[1].first >= 10) history.erase(history.begin());
        // the smallest size tried, and the fewest uncovered sets there
        long long size = -1, unc = -1;
        int who = -1;
        for (int i = 0; i < n; ++i) {
            const Row& r = now[i];
            if (r.smallestSize >= (1u << 30) || r.fewestThere >= (1u << 30)) continue;
            if (size < 0 || (long long)r.smallestSize < size || ((long long)r.smallestSize == size && (long long)r.fewestThere < unc)) { size = (long long)r.smallestSize; unc = (long long)r.fewestThere; who = i; }
        }
        if (size >= 0 && (fewSize < 0 || size < fewSize || (size == fewSize && unc < fewUnc))) {
            if (fewSize >= 0) fewSince = t;      // an improvement seen by the screen
            fewSize = size; fewUnc = unc; fewWorker = who;
        }
        long long cur = -1;      // fewest uncovered now among the workers at the smallest present size
        u64 small = ~0ull;
        for (const Row& r : now) small = std::min(small, r.size);
        for (const Row& r : now) if (r.size == small && (cur < 0 || (long long)r.uncovered < cur)) cur = (long long)r.uncovered;
        if (cur >= 0) { trend.push_back(cur); if (trend.size() > 240) trend.erase(trend.begin()); }
        // the smallest covering of the run, and its file, from the messages
        const int b = sh.bestBlocks;
        if (b < bestBlocks) {
            bestBlocks = b; bestAt = t; bestWorker = -1; bestFile.clear();
            std::lock_guard<std::mutex> l(sh.notes.mu);
            const std::string key = "covering with " + std::to_string(b) + " blocks";
            for (auto it = sh.notes.all.rbegin(); it != sh.notes.all.rend(); ++it) {
                const size_t k = it->second.find(key), arrow = it->second.find("-> "), w = it->second.find("worker ");
                if (k == std::string::npos || arrow == std::string::npos) continue;
                bestFile = it->second.substr(arrow + 3);
                if (w != std::string::npos) bestWorker = std::atoi(it->second.c_str() + w + 7);
                bestAt = it->first;
                break;
            }
            for (int i = 0; i < n && bestWorker < 0; ++i) if ((int)now[i].covering == b) bestWorker = i;
        }
    }

    // Colour only for a covering found (green) and the row of the best worker (cyan). Everything is also said in words or by a "*",
    // so the screen is the same without colour (NO_COLOR, or a terminal without it). Bold marks the name, the headings and the two main
    // numbers; dim marks the labels and the licence notice. Without colour both are left out, and the text is the same.
    static constexpr int GREEN = 32, CYAN = 36;
    std::string bold(const std::string& s) const { return term.colour ? "\x1b[1m" + s + "\x1b[22m" : s; }
    std::string dim(const std::string& s) const { return term.colour ? "\x1b[2m" + s + "\x1b[22m" : s; }
    // A label of 17 signs, dim; the value starts in the same column on every line.
    std::string label(const std::string& s) const { return dim(pad(s, 17, false)); }
    bool isBench() const { return command != "search"; }
    std::string tint(const std::string& s, int c) const { return term.colour ? "\x1b[" + std::to_string(c) + "m" + s + "\x1b[39m" : s; }

    // The best worker: the one with the smallest covering, else the one with the fewest uncovered sets at the smallest size. -1: none yet.
    int bestOne() const { return bestBlocks < (1 << 30) ? bestWorker : fewWorker; }

    // [█████░░░░░]  45%, of `width` signs inside the brackets; [#####.....] without UTF-8.
    std::string timeBar(double t, int width) const {
        if (cfg.seconds <= 0 || width < 4) return "";
        const double f = std::clamp(t / cfg.seconds, 0.0, 1.0);
        const int full = (int)(f * width + 0.5);
        char pct[16];
        std::snprintf(pct, sizeof pct, " %3d%%", (int)(f * 100));
        std::string s = "[";
        for (int i = 0; i < width; ++i) s += term.utf8 ? (i < full ? "\xe2\x96\x88" : "\xe2\x96\x91") : (i < full ? "#" : ".");      // full and light blocks
        return s + "]" + pct;
    }

    // Cuts a line to `cols` visible characters. Control sequences are not counted; a UTF-8 character counts once.
    static std::string cut(const std::string& s, int cols) {
        std::string out;
        int seen = 0;
        bool styled = false;
        for (size_t i = 0; i < s.size();) {
            if (s[i] == '\x1b') { size_t j = i + 1; if (j < s.size() && s[j] == '[') { ++j; while (j < s.size() && !(s[j] >= '@' && s[j] <= '~')) ++j; } out.append(s, i, j + 1 - i); styled = true; i = j + 1; continue; }
            size_t len = 1;
            const unsigned char c = (unsigned char)s[i];
            if (c >= 0xF0) len = 4; else if (c >= 0xE0) len = 3; else if (c >= 0xC0) len = 2;
            if (seen >= cols) { i += len; continue; }
            out.append(s, i, len); ++seen; i += len;
        }
        if (styled) out += "\x1b[0m";
        return out;
    }
    static std::string pad(std::string s, size_t w, bool right) {
        if (s.size() >= w) return s;
        return right ? std::string(w - s.size(), ' ') + s : s + std::string(w - s.size(), ' ');
    }

    double rateOf(int i) const {      // worker i, or all for -1, over the last 10 s
        if (history.size() < 2) return 0;
        const auto& a = history.front();
        const auto& b = history.back();
        const double dt = b.first - a.first;
        if (dt <= 0) return 0;
        u64 x = 0, y = 0;
        for (size_t j = 0; j < b.second.size(); ++j) if (i < 0 || (int)j == i) { x += a.second[j]; y += b.second[j]; }
        return (double)(y - x) / dt;
    }

    // The lowest and highest value of the bars that trendText(width) draws.
    std::pair<long long, long long> trendRange(size_t width) const {
        if (trend.empty()) return {-1, -1};
        const auto from = trend.end() - (long)std::min(width, trend.size());
        return {*std::min_element(from, trend.end()), *std::max_element(from, trend.end())};
    }

    std::string trendText(size_t width) const {
        if (trend.empty()) return "";
        const size_t n = std::min(width, trend.size());
        const auto from = trend.end() - (long)n;
        const auto [lo, hi] = trendRange(width);
        static const char* blocks[8] = {"\xe2\x96\x81", "\xe2\x96\x82", "\xe2\x96\x83", "\xe2\x96\x84", "\xe2\x96\x85", "\xe2\x96\x86", "\xe2\x96\x87", "\xe2\x96\x88"};
        static const char ascii[] = ".:-=+*#%";
        std::string s;
        for (auto it = from; it != trend.end(); ++it) {
            const int h = hi == lo ? 0 : (int)((*it - lo) * 7 / (hi - lo));
            if (term.utf8) s += blocks[h]; else s += ascii[h];
        }
        return s;
    }

    std::vector<std::string> frame(int cols, int rows, bool last) const {
        std::vector<std::string> L;
        const double t = sh.elapsed();
        const int n = (int)now.size();
        char b[256];
        // head
        std::snprintf(b, sizeof b, "%s %s", identity::NAME, identity::VERSION);
        std::string first = b;
        std::snprintf(b, sizeof b, "  %s  %s", identity::COPYRIGHT, identity::LICENCE);
        L.push_back(bold(first) + dim(b));      // name and version, then the short notice of the GNU GPL
        std::snprintf(b, sizeof b, "%s C(%d,%d,%d)", command.c_str(), cfg.v, cfg.k, cfg.t);
        std::string head = b, right = localTime() + " local";
        L.push_back(head + std::string(std::max(1, cols - 1 - (int)head.size() - (int)right.size()), ' ') + right);
        if (!note.empty()) L.push_back(note);
        L.push_back("");
        if (!isBench()) {      // bench says once, in its note, that no covering is possible
            std::snprintf(b, sizeof b, "%d   lowest allowed %d   lower bound %lld (%s)", cfg.target, cfg.lowestTarget, lower, term.utf8 ? "Sch\xc3\xb6nheim" : "Schonheim");
            L.push_back(label("target") + b);
        }
        // best covering
        if (bestBlocks < (1 << 30)) {
            std::string s = label("best covering") + tint(std::to_string(bestBlocks) + " blocks", GREEN);
            if (bestWorker >= 0) s += ", worker " + std::to_string(bestWorker);
            if (bestAt >= 0) s += ", at " + dur(bestAt);
            if (!bestFile.empty()) s += "   " + bestFile;
            L.push_back(s);
        } else if (!isBench()) L.push_back(label("best covering") + (cfg.target < lower ? "none possible: the target is below the lower bound" : "none yet"));
        // time, with a bar when there is a time limit
        std::string tm = dur(t);
        if (cfg.seconds > 0) tm += " of " + dur(cfg.seconds) + "  " + timeBar(t, std::clamp(cols - 1 - 17 - (int)tm.size() - 2 - 3 - 7, 4, 30));
        if (cfg.resume) tm += "   (resumed run; time of this session)";
        L.push_back(label("time") + tm);
        u64 total = 0;
        for (const Row& r : now) total += r.steps;
        const double avg = t - firstTime > 0 && firstTime >= 0 ? (double)(total - firstSteps) / (t - firstTime) : 0;
        L.push_back(label(perSecond()) + bold(rate(rateOf(-1)) + " last 10 s") + "   " + rate(avg) + " average   " + std::to_string(n) + (n == 1 ? " worker" : " workers"));
        // fewest uncovered
        if (fewSize >= 0) {
            std::string s = label("fewest uncovered") + bold(std::to_string(fewUnc) + " at " + std::to_string(fewSize) + " blocks") + ", worker " + std::to_string(fewWorker) + ", ";
            s += fewSince < 0 ? "at the start of the session" : dur(t - fewSince) + " ago";
            L.push_back(s);
        } else L.push_back(label("fewest uncovered") + "none yet");
        // trend: the room left after the label and the range "min A max B" decides how many bars are drawn
        const std::string lab = "   one sign per second";
        size_t bars = (size_t)std::max(8, cols - 1 - 17 - (int)lab.size() - 26);
        const auto [lo, hi] = trendRange(bars);
        const std::string range = lo < 0 ? "" : "   min " + std::to_string(lo) + " max " + std::to_string(hi);
        bars = (size_t)std::max(8, cols - 1 - 17 - (int)lab.size() - (int)range.size());
        L.push_back(label("trend") + trendText(bars) + range + dim(lab));
        L.push_back("");
        // workers
        L.push_back(bold(std::string("worker rule    size  uncovered     fewest  covering   ") + perSecond() + "  restarts") + "  * best");
        // lines above the rows; below them a blank line, "last events", the events (at least one line), a blank line, the stop line
        const int above = (int)L.size();
        const size_t events = std::min<size_t>(5, notesCount());
        int show = last ? n : std::max(1, rows - above - 2 - (events ? 2 + (int)events : 0));
        if (show >= n) show = n; else --show;
        const int star = bestOne();
        const auto num = [](u64 x) { return x >= (1u << 30) ? std::string("-") : std::to_string(x); };
        const auto fewest = [&](const Row& r) { return r.fewestThere >= (1u << 30) ? std::string("-") : num(r.fewestThere) + " @" + num(r.smallestSize); };      // "3 @32": at its size
        for (int i = 0; i < show; ++i) {
            const Row& r = now[i];
            std::snprintf(b, sizeof b, "%5d%c %-6s %5s %10s %10s %9s %9s %9s", i, i == star ? '*' : ' ', ruleName(cfg, i).substr(0, 6).c_str(), num(r.size).c_str(), num(r.uncovered).c_str(),
                fewest(r).c_str(), r.covering >= (1u << 30) ? "-" : std::to_string(r.covering).c_str(), rate(rateOf(i)).c_str(), std::to_string(r.restarts).c_str());
            L.push_back(i == star ? tint(b, CYAN) : std::string(b));
        }
        if (star >= show && star < n) {      // the best worker is always shown, also when its row does not fit
            const Row& r = now[star];
            std::snprintf(b, sizeof b, "%5d* %-6s %5s %10s %10s %9s %9s %9s", star, ruleName(cfg, star).substr(0, 6).c_str(), num(r.size).c_str(), num(r.uncovered).c_str(),
                fewest(r).c_str(), r.covering >= (1u << 30) ? "-" : std::to_string(r.covering).c_str(), rate(rateOf(star)).c_str(), std::to_string(r.restarts).c_str());
            if (show > 1) { L.pop_back(); --show; }
            L.push_back(tint(b, CYAN));
        }
        if (show < n) L.push_back("   and " + std::to_string(n - show - (star >= show && star < n ? 1 : 0)) + " more workers");
        // events
        {      // the last events, only when there are any
            std::lock_guard<std::mutex> l(sh.notes.mu);
            const size_t k = std::min<size_t>(5, sh.notes.all.size());
            if (k) { L.push_back(""); L.push_back(bold("last events")); }
            for (size_t j = sh.notes.all.size() - k; j < sh.notes.all.size(); ++j) L.push_back("  " + pad(dur(sh.notes.all[j].first), 7, true) + "  " + strip(sh.notes.all[j].second));
        }
        L.push_back("");
        if (isBench()) L.push_back(last ? "This part of the test has ended." : gStop ? "Stopping the test." : "Ctrl+C stops the test");
        else if (last) L.push_back("The search has ended. Record: log.jsonl in the run folder; a summary follows.");
        else if (gStop) L.push_back("Stopping: every worker saves its state. --resume 1 continues the run.");
        else L.push_back("Ctrl+C stops the search. Every worker saves its state; --resume 1 continues.");
        for (std::string& l : L) l = cut(l, std::max(10, cols - 1));
        if (!last && (int)L.size() > rows) L.resize((size_t)std::max(1, rows));      // never taller than the window, so nothing scrolls
        return L;
    }
    size_t notesCount() const { std::lock_guard<std::mutex> l(sh.notes.mu); return sh.notes.all.size(); }
    static std::string strip(const std::string& s) {      // "[   12.34s] worker 3: ..." -> "worker 3: ...": the time stands before it
        const size_t e = s.find("] ");
        return s.size() > 1 && s[0] == '[' && e != std::string::npos ? s.substr(e + 2) : s;
    }
};

}  // namespace screen
