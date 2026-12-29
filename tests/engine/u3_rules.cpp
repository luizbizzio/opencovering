// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Luiz Bizzio
// Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
// U3: rules that neither the self-test nor N3 reaches. Frozen blocks, locked points, scores for dropping a block, kept and
// halved weights, ages of blocks. The last part also shows the defect N1-13 with an engine before step 7; run_tests.py compares it
// with known_defects.tsv.
//
// A state can become complete at any move; in N3, (65,17,3) with 84 blocks did so after 21 to 81 steps in most runs. No part
// depends on an incomplete state: a complete one is kept, and the search starts again with the same number of blocks.
// Each part prints what it really did in each phase. run_tests.py reports "not informative" if a phase did nothing.
#include "check.hpp"
#include <functional>
using namespace test;

struct Phases {                                  // name of a phase -> moves, proposals or changed blocks
    std::string s;
    void add(const std::string& name, i64 n) { s += (s.empty() ? "" : ",") + jsonStr(name) + ":" + std::to_string(n); }
};
static i64 result(const char* part, i64 checks, const Phases& phases, const Differences& d) {
    Line().text("test", "U3").text("variant", variant()).text("part", part).number("checks", checks).put("phases", "{" + phases.s + "}")
        .number("differences", d.n).text("first", d.first).print();
    return d.n;
}

// Moves as in Worker::run(), with a new start from a complete state.
struct Moves {
    static constexpr i64 MOST = 5000;            // moves of one phase
    Worker<3>& w;
    const TestCell& c;
    const fs::path& out;
    std::string name;                            // of the folders for complete states
    std::function<void()> before = [] {}, after = [] {}, started = [] {};
    int coverings = 0;
    i64 since = 0;                               // moves since the last start or the last action of the test

    void start() { w.freshStart(); since = 0; started(); }
    void keepIfComplete() { if (w.st.unc.empty()) keepCovering(w.st, c, out, name + "_" + std::to_string(++coverings)); }
    void leaveComplete() {
        for (int a = 0; w.st.unc.empty(); ++a) {
            if (a == 100) throw std::runtime_error("100 starts in a row gave a complete state");
            keepIfComplete();
            start();
        }
    }
    // At least `least` moves, then more until ready() holds, but not more than MOST. Returns their number.
    // The state is incomplete afterwards.
    template <class F>
    i64 make(i64 least, F&& ready) {
        since = 0;
        for (i64 made = 0;; ++made, ++since) {
            leaveComplete();
            if ((made >= least && ready()) || made >= MOST) return made;
            before();
            ++w.step;
            w.wlsMove();
            w.noteBest();
            after();
        }
    }
    i64 make(i64 least) { return make(least, [] { return true; }); }
    template <class F>
    i64 changedBlocks(F&& action) {              // for actions that keep the numbers of the blocks
        const Cover old = w.st.blocks();
        action();
        const Cover now = w.st.blocks();
        i64 n = 0;
        for (size_t i = 0; i < old.size(); ++i) n += old[i] != now[i];
        return n;
    }
};
static bool sameBlocks(Cover a, Cover b) {       // in any order
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    return a == b;
}

static i64 frozenBlocks(const fs::path& in, const fs::path& out) {
    Config cfg = fixedSize(C65, 84, in);
    cfg.freeze = 0.5; cfg.stall = 4096;
    Shared shared;
    Worker<3> w(cfg, shared, 0);
    Recount<3> own(65);
    own.count(cfg.children[0]);
    std::vector<Mask> expected;                  // blocks with at least half of their 680 triples private
    for (const Block& p : cfg.children[0]) {
        if (2 * own.privateCount(p) < 680) continue;
        Mask m;
        for (int x : p) m.set(x);
        expected.push_back(m);
    }
    std::sort(expected.begin(), expected.end());
    Differences d;
    i64 checks = 0;
    auto check = [&](const std::string& where) {
        ++checks;
        int n = 0;
        for (int i = 0; i < w.st.b; ++i) {
            const bool is = std::binary_search(expected.begin(), expected.end(), w.st.mask[i]);
            d.expect(is == w.isFrozen(i), where + ": mark of a block");
            n += is;
        }
        d.expect(n == (int)expected.size() && w.frozenCount == n, where + ": a frozen block changed or was dropped");
    };
    Phases phases;
    Moves m{w, C65, out, "frozen"};
    m.started = [&] {
        d.expect(!expected.empty() && w.frozenMasks == expected, "start: set of frozen blocks");
        check("start");
    };
    m.after = [&] { check("move"); };
    m.start();
    phases.add("moves", m.make(500));
    phases.add("blocks changed by the kick", m.changedBlocks([&] { w.kickBlocks(3); }));
    check("kick");
    phases.add("blocks changed by the drift", m.changedBlocks([&] { w.drift(2000); }));
    check("drift");
    w.restoreBest();
    check("back to the best state");
    i64 proposals = 0, accepted = 0;
    while (proposals < 4096) {                   // saBatch() ends early if the state becomes complete
        m.leaveComplete();
        const u64 step = w.step, old = w.accepted;
        w.saBatch((int)std::min<i64>(1024, 4096 - proposals));
        proposals += (i64)(w.step - step);
        accepted += (i64)(w.accepted - old);
        check("annealing");
    }
    phases.add("annealing proposals", proposals);
    phases.add("annealing accepted", accepted);
    m.keepIfComplete();
    w.st.audit();
    return result("frozen blocks", checks, phases, d);
}

static i64 lockedPoints(const fs::path& in, const fs::path& out) {
    Config cfg = fixedSize(C65, 84, in);
    for (int i = 0; i < 6; ++i) {                // the first ten points of the first six blocks
        Mask m;
        for (int j = 0; j < 10; ++j) m.set(cfg.children[0][i][j]);
        cfg.planes.push_back(m);
    }
    const size_t sets = cfg.planes.size();
    Shared shared;
    Worker<3> w(cfg, shared, 0);
    Differences d;
    i64 checks = 0;
    using Table = std::vector<std::vector<char>>; // block, label set: 1 if the block holds the whole set
    auto look = [&] {
        Table h(w.st.b, std::vector<char>(sets, 0));
        for (int i = 0; i < w.st.b; ++i) for (size_t s = 0; s < sets; ++s) {
            int inside = 0;
            for (int j = 0; j < 17; ++j) inside += cfg.planes[s].has(w.st.row(i)[j]);
            h[i][s] = inside == 10;
        }
        return h;
    };
    Table has;
    auto check = [&](const std::string& where) { // a block that holds a whole set must keep it
        const Table now = look();
        for (size_t i = 0; i < now.size(); ++i) for (size_t s = 0; s < sets; ++s) d.expect(!has[i][s] || now[i][s], where + ": a locked point left its block");
        has = now;
        ++checks;
    };
    Phases phases;
    Moves m{w, C65, out, "locked"};
    m.started = [&] {
        has = look();
        i64 here = 0;
        for (const auto& h : has) here += std::count(h.begin(), h.end(), (char)1);
        d.expect(here > 0, "start: no block holds a whole label set");
        ++checks;
    };
    m.after = [&] { check("move"); };
    m.start();
    phases.add("moves", m.make(1000));
    phases.add("blocks changed by the kick", m.changedBlocks([&] { w.kickBlocks(3); }));
    check("kick");
    phases.add("blocks changed by the drift", m.changedBlocks([&] { w.drift(5000); }));
    check("drift");
    m.keepIfComplete();
    w.st.audit();
    return result("locked points", checks, phases, d);
}

// Own scores: weight and number of the private triples, and how many are "hard": none of their pairs lies in another block.
struct Scores { std::vector<i64> weight, number, hard; };
static Scores ownScores(const State<3>& s, Recount<3>& own) {
    const Cover blocks = s.blocks();
    own.count(blocks);
    Recount<2> pairs(s.v);
    pairs.count(blocks);
    std::vector<i32> w;
    own.weights(s, w);
    Scores out;
    for (const Block& p : blocks) {
        i64 weight = 0, number = 0, hard = 0;
        own.each(p, [&](u32 x, int a, int b, int c) {
            if (own.n[x] != 1) return;
            ++number;
            weight += w[x];
            hard += pairs.n[pairs.at(a, b, 0)] == 1 && pairs.n[pairs.at(a, c, 0)] == 1 && pairs.n[pairs.at(b, c, 0)] == 1;
        });
        out.weight.push_back(weight);
        out.number.push_back(number);
        out.hard.push_back(hard);
    }
    return out;
}
static Cover withoutSmallest(const State<3>& s, const std::vector<std::pair<i64, i64>>& score) {   // first smallest score, as dropTo() with a pool of 1
    Cover c = s.blocks();
    c.erase(c.begin() + (std::min_element(score.begin(), score.end()) - score.begin()));
    return c;
}

static i64 scores(const fs::path& in, const fs::path& out) {
    Differences d;
    i64 checks = 0;
    Phases phases;
    {   // weights: 137 blocks after 500 moves, then one drop to 136 without a further move
        Config cfg = fixedSize(C57, 137, in);
        cfg.portfolio = {"u0"}; cfg.dropWeighted = true; cfg.pool = 1;
        Shared shared;
        Worker<3> w(cfg, shared, 0);
        Recount<3> own(57);
        own.attach(w.st);
        Moves m{w, C57, out, "scores"};
        Scores s;
        auto unequal = [&] {                     // blocks in which weight and number of the private triples differ
            s = ownScores(w.st, own);
            i64 n = 0;
            for (int i = 0; i < w.st.b; ++i) n += s.weight[i] != s.number[i];
            return n;
        };
        m.start();
        phases.add("moves", m.make(500, [&] { return unequal() > 0; }));
        phases.add("blocks with unequal weight and number", unequal());
        std::vector<std::pair<i64, i64>> order;
        for (int i = 0; i < w.st.b; ++i) {
            ++checks;
            d.expect(w.privateWeight(i) == s.weight[i], "weight of the private triples");
            d.expect(w.st.privateCount(i) == s.number[i], "number of private triples");
            d.expect(w.hardPrivate(i) == s.hard[i], "number of hard private triples");
            order.push_back({s.weight[i], 0});
        }
        const Cover rest = withoutSmallest(w.st, order);
        w.dropTo(136);
        d.expect(sameBlocks(rest, w.st.blocks()), "--drop-weighted dropped another block");
        m.keepIfComplete();
    }
    {   // hard triples need an incomplete set of blocks: three blocks written by hand, no move, no search
        const Cover three = {{0, 1, 2, 3, 4, 5}, {4, 5, 6, 7, 8, 9}, {9, 10, 11, 12, 13, 14}};
        Config cfg;
        cfg.v = 20; cfg.k = 6; cfg.t = 3; cfg.start = 3; cfg.target = 3; cfg.init = "child"; cfg.dropHard = true; cfg.pool = 1;
        cfg.children.push_back(three);
        Shared shared;
        Worker<3> w(cfg, shared, 0);
        Recount<3> own(20);
        own.attach(w.st);
        w.freshStart();
        const Scores s = ownScores(w.st, own);
        d.expect(s.hard == std::vector<i64>{16, 16, 20}, "own count of the example written by hand");
        std::vector<std::pair<i64, i64>> order;
        for (int i = 0; i < w.st.b; ++i) {
            ++checks;
            d.expect(w.hardPrivate(i) == s.hard[i], "number of hard private triples, three blocks");
            order.push_back({s.hard[i], s.number[i]});
        }
        const Cover rest = withoutSmallest(w.st, order);
        w.dropTo(2);
        d.expect(sameBlocks(rest, w.st.blocks()), "--drop-hard dropped another block");
    }
    return result("scores for dropping a block", checks, phases, d);
}

static i64 keptWeights(const fs::path& in, const fs::path& out) {
    Differences d;
    Phases phases;
    i64 checks = 0;
    for (int keep = 0; keep < 3; ++keep) {
        Config cfg = fixedSize(C57, 137, in);
        cfg.portfolio = {"g0.2"}; cfg.keepWeights = keep; cfg.drift = 2000;
        Shared shared;
        Worker<3> w(cfg, shared, 0);
        Recount<3> own(57);
        own.attach(w.st);
        Moves m{w, C57, out, "weights_" + std::to_string(keep)};
        m.start();
        auto again = [&](const char* action_name, auto&& action) {
            const std::string where = "--keep-weights " + std::to_string(keep) + ", " + action_name;
            std::vector<i32> before, after;
            // a new start sets all weights to 1, so the last 20 moves must belong to one attempt
            phases.add(where + ": moves", m.make(300, [&] { return m.since >= 20; }));
            own.weights(w.st, before);
            const double delta = w.delta;
            phases.add(where + ": raised weights", std::count_if(before.begin(), before.end(), [](i32 x) { return x > 1; }));
            action();
            own.weights(w.st, after);
            for (size_t x = 0; x < before.size(); ++x) {
                const i32 expected = keep == 0 ? 1 : keep == 1 || before[x] == 1 ? before[x] : before[x] / 2;
                if (after[x] != expected) d.add(where + ": weight");
            }
            d.expect(w.delta == (keep == 0 ? 1 : keep == 2 && delta >= 2 ? delta * 0.5 : delta), where + ": size of the next raise");
            d.expect(w.st.b == 137, where + ": number of blocks");
            w.st.audit();
            own.compare(w.st, d, where);
            ++checks;
        };
        again("back to the best state", [&] { w.restoreBest(); });
        again("back to the last covering", [&] {
            w.lineage.clear();
            for (const Block& p : cfg.children[0]) w.lineage.insert(w.lineage.end(), p.begin(), p.end());
            w.aim = 137;
            w.redrop();
        });
        m.keepIfComplete();
    }
    return result("kept and halved weights", checks, phases, d);
}

static i64 ages(const fs::path& in, const fs::path& out) {
    Config cfg = fixedSize(C65, 84, in);
    cfg.tieAge = true;
    Shared shared;
    Worker<3> w(cfg, shared, 0);
    Differences d;
    Phases phases;
    i64 checks = 0;
    Moves m{w, C65, out, "ages"};
    std::vector<u64> old;
    Cover blocks;
    u64 accepted = 0;
    m.before = [&] { old = w.stamp; blocks = w.st.blocks(); accepted = w.accepted; };
    m.after = [&] {
        const Cover now = w.st.blocks();
        for (int b = 0; b < w.st.b; ++b) {       // an overwritten block (accepted unchanged) gets no age in this engine
            const bool changed = now[b] != blocks[b] && w.accepted != accepted;
            d.expect(w.stamp[b] == (changed ? w.step : old[b]), "move: age of a block");
        }
        ++checks;
    };
    auto aged = [&] { return (i64)w.stamp.size() - (i64)std::count(w.stamp.begin(), w.stamp.end(), (u64)0); };
    const int last = 83;
    m.start();
    phases.add("moves", m.make(500, [&] { return w.stamp[last] != 0 && w.stamp[last] != w.stamp[0]; }));
    phases.add("age of the last block", (i64)w.stamp[last]);
    const u64 age = w.stamp[last];
    w.removeBlock(0);                            // 83 blocks, and no move from here
    d.expect(w.stamp[0] == age && w.stamp[last] == 0, "removed block: ages");
    m.keepIfComplete();
    phases.add("aged blocks before the best state", aged());
    w.restoreBest();
    d.expect(aged() == 0, "back to the best state: ages are not 0");
    checks += 2;
    m.start();                                   // N1-13: ages after a new start. At least 10 moves of one attempt come before it
    phases.add("moves before the last new start", m.make(50, [&] { return m.since >= 10; }));
    const i64 before = aged();
    phases.add("aged blocks before the last new start", before);
    m.start();
    Line().text("test", "U3").text("variant", variant()).text("part", "new start").text("finding", "N1-13").number("aged_before", before).number("aged_after", aged())
        .text("state", !before ? "not reached" : aged() ? "shown" : "not shown").print();
    m.keepIfComplete();
    return result("ages of blocks", checks, phases, d);
}

int main(int argc, char** argv) {
    return run(argc, argv, 3, "u3_rules <IN> <OUT>", [](const fs::path& in, const fs::path& out) {
        i64 n = frozenBlocks(in, out);
        n += lockedPoints(in, out);
        n += scores(in, out);
        n += keptWeights(in, out);
        n += ages(in, out);
        Line().text("test", "U3").text("end", "yes").number("differences", n).print();
        return n != 0;
    });
}
