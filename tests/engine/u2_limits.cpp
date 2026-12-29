// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Luiz Bizzio
// Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
// U2: the size limits v = 127 and k = 32.
//
// (a) 12 random blocks, with a full audit and an own recount after every move or group. SYNTHETIC TEST BELOW A PROVEN LOWER
//     BOUND: the Schoenheim bounds are 84, 20, 15, 10,416 and 1,334 blocks, so these states can never be a covering.
// (b) Point deletion from a (128,32,3) covering with 84 blocks: every point of AG(3,4) doubled, in its 84 planes.
//     The start has 84 blocks, the proven minimum of (127,32,3).
#include "check.hpp"
using namespace test;

template <int T>
i64 synthetic(int v, int k, bool annealing) {
    Config cfg;
    cfg.v = v; cfg.k = k; cfg.t = T; cfg.start = 12; cfg.target = 12; cfg.init = "random"; cfg.seed = 5; cfg.wcap = 8; cfg.localMin = true;
    if (annealing) { cfg.algo = "sa"; cfg.stall = 20480; }
    Shared shared;
    Worker<T> w(cfg, shared, 0);
    Recount<T> own(v);
    own.attach(w.st);
    Differences d;
    auto check = [&](const std::string& where) {
        if (w.st.unc.empty()) throw std::runtime_error("12 blocks below a proven lower bound cannot be complete");
        if (w.st.b != 12) d.add(where + ": number of blocks");
        w.st.audit();                            // the check of the engine itself; throws
        own.compare(w.st, d, where);
    };
    w.freshStart();
    check("start");
    const int groups = annealing ? 20 : 120;     // 20,480 proposals or 120 moves
    for (int i = 1; i <= groups; ++i) {
        if (annealing) w.saBatch(1024);
        else { ++w.step; w.wlsMove(); w.noteBest(); }
        check("group " + std::to_string(i));
        if (!annealing && i == groups / 2) { w.restoreBest(); w.kickBlocks(3); check("restart"); }
    }
    Line().text("test", "U2a").text("variant", variant()).number("v", v).number("k", k).number("t", T).text("algorithm", annealing ? "sa" : "wls")
        .number("steps", (i64)w.step).number("accepted", (i64)w.accepted).number("differences", d.n).text("first", d.first).print();
    return d.n;
}

// The 84 planes of AG(3,4), each point p replaced by 2p and 2p + 1.
static Cover doubledPlanes() {
    auto times = [](int a, int b) {              // GF(4) with x^2 = x + 1
        const int r = (b & 1 ? a : 0) ^ (b & 2 ? a << 1 : 0);
        return r & 4 ? r ^ 7 : r;
    };
    std::vector<std::array<int, 3>> normals;
    for (int a = 0; a < 4; ++a) for (int b = 0; b < 4; ++b) normals.push_back({1, a, b});
    for (int a = 0; a < 4; ++a) normals.push_back({0, 1, a});
    normals.push_back({0, 0, 1});
    Cover out;
    for (const auto& n : normals) for (int c = 0; c < 4; ++c) {
        Block p;
        for (int q = 0; q < 64; ++q) {
            if ((times(n[0], q >> 4) ^ times(n[1], (q >> 2) & 3) ^ times(n[2], q & 3)) != c) continue;
            p.push_back((u8)(2 * q));
            p.push_back((u8)(2 * q + 1));
        }
        out.push_back(p);
    }
    return out;
}

static i64 deletion(const Cover& parent, const std::string& mode) {
    Differences d;
    Recount<3> big(128), small(127);
    big.count(parent);
    if (parent.size() != 84 || big.uncovered) throw std::runtime_error("the parent is not a covering with 84 blocks");
    State<3> P(128, 32, 84);
    P.load(parent);
    P.audit();
    big.attach(P);
    big.compare(P, d, "parent");                 // big now holds the counts of the parent, with its block numbers
    Rng rng(1);
    i64 cases = 0, holes = 0, left = 0;
    for (int x : {0, 63, 127}) for (bool lastBlock : {false, true}) {
        int A = lastBlock ? P.b - 1 : 0;
        while (P.mask[A].has(x)) A += lastBlock ? -1 : 1;
        const std::string where = mode + ", point " + std::to_string(x + 1) + ", block " + std::to_string(A + 1);
        Deletion<3> del(P, x, A);                // the same calls as in Worker::freshStart()
        Fill f;
        f.misses = (int)del.holes.size();
        if (mode != "pad") {
            FillProblem problem(del.coreMask, del.holes);
            f = problem.greedy(rng);
            if (mode == "exact") {
                const int greedy = f.misses;
                f = problem.exact(f, 20000);
                d.expect(f.misses <= greedy, where + ": exact fill worse than greedy");
            }
        }
        const Cover child = applyDeletion(P, x, A, del, f, rng);
        d.expect((int)del.holes.size() == big.privateCount(parent[A]), where + ": number of holes");
        d.expect(child.size() <= 83, where + ": number of blocks");
        for (const Block& p : child) d.expect(p.size() == 32, where + ": size of a block");
        small.count(child);
        d.expect(small.uncovered <= f.misses, where + ": more uncovered triples than predicted");
        auto old = [&](int p) { return p >= x ? p + 1 : p; };
        for (int a = 0; a < 127; ++a) for (int b = a + 1; b < 127; ++b) for (int c = b + 1; c < 127; ++c) {
            if (small.n[small.at(a, b, c)]) continue;
            const u32 r = big.at(old(a), old(b), old(c));
            if (big.n[r] != 1 || big.owner[r] != A) d.add(where + ": a triple is lost that was not private to the removed block");
        }
        ++cases;
        holes += (i64)del.holes.size();
        left += small.uncovered;
    }
    Config cfg;                                  // and the start of a search, without a move
    cfg.v = 127; cfg.k = 32; cfg.t = 3; cfg.target = 84; cfg.init = mode; cfg.seed = 5; cfg.wcap = 8; cfg.localMin = true;
    cfg.parents.push_back(parent);
    Shared shared;
    Worker<3> w(cfg, shared, 0);
    w.freshStart();
    w.st.audit();
    small.attach(w.st);
    small.compare(w.st, d, mode + ", start of a search");
    d.expect(w.st.b == 84, mode + ", start of a search: number of blocks");
    Line().text("test", "U2b").text("variant", variant()).text("mode", mode).number("cases", cases).number("holes", holes).number("left_uncovered", left)
        .number("uncovered_at_start", (i64)w.st.unc.size()).number("differences", d.n).text("first", d.first).print();
    return d.n;
}

int main(int argc, char** argv) {
    return run(argc, argv, 3, "u2_limits <IN> <OUT>", [](const fs::path&, const fs::path&) {
        i64 n = 0;
        for (bool annealing : {false, true}) {
            n += synthetic<3>(127, 32, annealing);
            n += synthetic<2>(127, 32, annealing);
            n += synthetic<3>(65, 32, annealing);
            n += synthetic<3>(64, 4, annealing);
            n += synthetic<2>(127, 4, annealing);
        }
        const Cover parent = doubledPlanes();
        for (const char* mode : {"pad", "greedy", "exact"}) n += deletion(parent, mode);
        Line().text("test", "U2").text("end", "yes").number("differences", n).print();
        return n != 0;
    });
}
