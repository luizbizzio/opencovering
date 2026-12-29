// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Luiz Bizzio
// Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
// history.tsv in the run folder: the numbers of every worker over time (docs/TERMINAL_SCREEN.md, section 6).
//
// Only the main thread, which also draws the screen, writes it. It reads live::Board, as the screen does, so no worker waits and no move
// changes. One row per worker every second in the first minute of the run, then every 10 seconds, and once at the end. A resume appends
// to the same file; its time goes on from the time of the run so far, and never below the last time already in the file (1.0.0: the
// checkpoints hold the time of the workers, which ends a few milliseconds before the last row of the main thread). A failed write stops
// the file, never the search. Only a regular file with one name is written (review of 1.0.0, B1); otherwise there is no history, and a
// message says so.
#pragma once
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include "worker.hpp"

namespace history {

constexpr unsigned long long LIMIT = 64ull << 20;      // bytes; after that one last line says so, and no row is added

class Writer {
public:
    // offset: seconds of the run before this session (0 for a new start).
    Writer(const Config& cfg, Shared& sh, double offset) : sh(sh), offset(offset) {
        if (!sh.board) return;
        const fs::path p = toPath(cfg.dir) / "history.tsv";
        std::string why;
        const Appended a = openAppend(p, why);
        if (!a.f) { sh.say("history.tsv is not written: " + why + ". The search goes on\n"); return; }
        f = a.f;
        const bool fresh = a.size == 0;
        bytes = a.size;
        full = bytes >= LIMIT;
        if (!a.endsLine) put("\n");      // a row cut off by a crash stays, and the next one begins a line of its own
        if (!fresh) floor = lastTime(p);
        if (fresh) put("time\tworker\tsize\tuncovered\tfewest\tfewest_size\tsteps\trestarts\n");      // before 1.0.0 review: swaps, the same numbers
        else put("# resumed\n");
    }
    ~Writer() { if (f) std::fclose(f); }
    Writer(const Writer&) = delete;
    Writer& operator=(const Writer&) = delete;

    // Called often by the main thread; writes when a row is due. last: the end of the session, always written.
    void tick(double t, bool last = false) {
        if (!f || full) return;
        if (!last && t < next) return;
        const double run = std::max(offset + t, floor);
        next = t + (run < 60 ? 1.0 : 10.0);
        const auto get = [](const std::atomic<uint64_t>& a) { return a.load(std::memory_order_relaxed); };
        const auto num = [](uint64_t x) { return x >= (1u << 30) ? std::string("-") : std::to_string(x); };
        std::string rows;
        char b[64];
        std::snprintf(b, sizeof b, "%.3f", run);      // milliseconds; 0.1 s before the review of 1.0.0 (S11)
        for (int i = 0; i < sh.board->n; ++i) {
            const live::Worker& w = sh.board->w[i];
            rows += std::string(b) + "\t" + std::to_string(i) + "\t" + num(get(w.size)) + "\t" + num(get(w.uncovered)) + "\t" + num(get(w.fewestThere)) + "\t" +
                    num(get(w.smallestSize)) + "\t" + std::to_string(get(w.steps)) + "\t" + std::to_string(get(w.restarts)) + "\n";
        }
        if (last && rows == written) return;      // the same rows at the same time are not written twice (S11)
        written = rows;
        if (bytes + rows.size() > LIMIT) { put("# the file reached its limit of 64 MiB; no more rows are written\n"); full = true; return; }
        put(rows);
        if (f && std::fflush(f) != 0) fail("cannot be written");
    }

private:
    Shared& sh;
    double offset, next = 0, floor = 0;
    FILE* f = nullptr;
    std::string written;      // the last rows
    unsigned long long bytes = 0;
    bool full = false;

    void put(const std::string& s) {
        if (!f) return;
        if (std::fwrite(s.data(), 1, s.size(), f) != s.size()) { fail("cannot be written"); return; }
        bytes += s.size();
    }
    // The time of the last row of an existing file: the first field of its last line that is not a note. 0 if there is none.
    static double lastTime(const fs::path& p) {
        FILE* r = openFile(p, "rb");
        if (!r) return 0;
        std::string tail(65536, '\0');
        std::fseek(r, 0, SEEK_END);
        const long size = std::ftell(r);
        const long from = size > (long)tail.size() ? size - (long)tail.size() : 0;
        std::fseek(r, from, SEEK_SET);
        tail.resize(std::fread(tail.data(), 1, tail.size(), r));
        std::fclose(r);
        size_t end = tail.size();
        while (end > 0) {
            const size_t begin = tail.rfind('\n', end - 1) == std::string::npos ? 0 : tail.rfind('\n', end - 1) + 1;
            const std::string line = tail.substr(begin, end - begin);
            if (!line.empty() && line[0] != '#' && line[0] != 't') { char* stop = nullptr; const double x = std::strtod(line.c_str(), &stop); return stop != line.c_str() ? x : 0; }
            if (begin == 0) break;
            end = begin - 1;
        }
        return 0;
    }
    void fail(const std::string& why) {      // once; the search goes on
        if (f) { std::fclose(f); f = nullptr; }
        sh.say("history.tsv " + why + "; it is not written any more. The search goes on\n");
    }
};

}  // namespace history
