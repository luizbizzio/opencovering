// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Luiz Bizzio
// Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
// What the workers publish for the live screen (docs/TERMINAL_SCREEN.md, section 4), and the list of messages that it shows.
//
// A worker writes its numbers with relaxed atomic stores where it already reads the clock. It draws no random number, holds no lock and
// waits for nothing, so its moves are those of version 0.1.0. Only the main thread reads them.
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <memory>
#include <mutex>
#include <string>

namespace live {

// One cache line per worker, so that no two workers write into the same line.
struct alignas(64) Worker {
    std::atomic<uint64_t> steps{0};       // moves, in annealing proposals, over all sessions
    std::atomic<uint64_t> size{0};        // blocks of the present state
    std::atomic<uint64_t> uncovered{0};   // uncovered sets of the present state
    std::atomic<uint64_t> best{0};        // fewest uncovered sets at the present size
    std::atomic<uint64_t> covering{0};    // smallest covering of this worker; 0: none
    std::atomic<uint64_t> smallestSize{0};      // smallest size tried, and the fewest uncovered sets seen there; 0: not yet
    std::atomic<uint64_t> fewestThere{0};
    std::atomic<uint64_t> restarts{0};
};
static_assert(sizeof(Worker) == 64, "one cache line per worker");

// The numbers of all workers. Made before the first worker, and never resized.
struct Board {
    std::unique_ptr<Worker[]> w;
    int n = 0;
    explicit Board(int workers) : w(new Worker[workers]), n(workers) {}
};

// Messages of the workers. Without the screen they are printed at once, as in version 0.1.0. With it they are kept for the screen, and
// printed after it ends, so the terminal keeps them. `mu` is held only to append or copy; never while anything is written.
struct Notes {
    std::mutex mu;
    std::atomic<bool> screen{false};
    std::deque<std::pair<double, std::string>> all;      // time of the session, text without the end of line
    static constexpr size_t KEEP = 1000;                  // the oldest are dropped from the screen's list beyond this
    size_t dropped = 0;
    void say(double wall, const std::string& line) {      // line: with its end of line, as printed
        if (!screen) { std::fputs(line.c_str(), stdout); std::fflush(stdout); return; }
        std::string text = line;
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
        std::lock_guard<std::mutex> l(mu);
        all.emplace_back(wall, std::move(text));
        if (all.size() > KEEP) { all.pop_front(); ++dropped; }
    }
    // A line that only the screen shows; without the screen nothing is printed, so the output stays that of version 0.1.0.
    void screenOnly(double wall, const std::string& text) {
        if (!screen) return;
        std::lock_guard<std::mutex> l(mu);
        all.emplace_back(wall, text);
        if (all.size() > KEEP) { all.pop_front(); ++dropped; }
    }
};

}  // namespace live
