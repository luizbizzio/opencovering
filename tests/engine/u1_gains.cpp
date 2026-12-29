// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Luiz Bizzio
// Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
// U1 (R-08): the gain by which the search chooses a move, against an independent count with the same weights.
//
// Before each move all weights are copied. After it, the uncovered sets are counted again from the blocks. The gain that
// wlsMove() used (trG, set when `trace` is not 0) must equal the fall of the weighted sum with the OLD weights.
// Limit: this shows that the gain of the chosen move is right, not that no better move was missed.
#include "check.hpp"
using namespace test;

// 2,000 moves for each rule. If restarts leave fewer than 1,000 compared moves with unequal weights, the test goes on, up to
// 10,000 moves. If 1,000 are not reached even then, run_tests.py reports "not informative".
constexpr int MOVES = 2000, NEEDED = 1000, MOST = 10000, MOST_STARTS = 10000;

template <int T>
i64 one(const TestCell& cell, int blocks, const char* rule, int gainEval, const fs::path& in, const fs::path& out) {
    static const char* const METHOD[] = {"uncov", "pairs", "auto"};
    Config cfg = fixedSize(cell, blocks, in);
    cfg.portfolio = {rule};
    cfg.gainEval = gainEval;
    cfg.trace = 1;                               // only makes wlsMove() keep its gain; nothing is written
    Shared shared;
    Worker<T> w(cfg, shared, 0);
    Recount<T> own(cell.v);
    own.attach(w.st);
    std::vector<i32> weight;
    Differences d;
    i64 moves = 0, compared = 0, undefined = 0, unequal = 0, weightsMatter = 0, coverings = 0;
    int starts = 0;
    auto begin = [&] {
        if (++starts > MOST_STARTS) throw std::runtime_error("too many starts");
        w.freshStart();
        if (w.st.b != blocks) throw std::runtime_error("another number of blocks after the start");
        own.count(w.st.blocks());
    };
    begin();
    auto keep = [&] {
        ++coverings;
        keepCovering(w.st, cell, out, std::string(cell.name) + "_" + rule + "_" + METHOD[gainEval] + "_" + std::to_string(coverings));
    };
    while (moves < MOVES || (unequal < NEEDED && moves < MOST)) {
        if (w.st.unc.empty()) {                  // complete: keep it and start again with the same number of blocks
            keep();
            begin();
            continue;
        }
        own.weights(w.st, weight);
        const auto ends = std::minmax_element(weight.begin(), weight.end());
        const bool different = *ends.first != *ends.second;
        const i64 before = own.weighted(weight), numberBefore = own.uncovered;
        w.trG = w.trL = w.trM = w.trU = 0;
        w.trN = w.trNeg = 0;
        ++w.step;
        w.wlsMove();
        ++moves;
        own.count(w.st.blocks());
        if (own.uncovered != (i64)w.st.unc.size()) d.add("number of uncovered sets after move " + std::to_string(moves));
        // trNeg counts gains <= 0, so the move had a defined gain exactly if one of the two is set
        if (!w.trNeg && !(w.trG > 0)) { ++undefined; continue; }
        const i64 fall = before - own.weighted(weight);
        ++compared;
        unequal += different;
        weightsMatter += fall != numberBefore - own.uncovered;
        if ((double)fall != w.trG) d.add("move " + std::to_string(moves) + ": gain " + std::to_string((i64)w.trG) + ", own count " + std::to_string(fall));
    }
    if (w.st.unc.empty()) keep();                // the last move
    Line().text("test", "U1").text("variant", variant()).text("cell", cell.name).number("blocks", blocks).text("rule", rule).text("gain", METHOD[gainEval])
        .number("moves", moves).number("compared", compared).number("undefined", undefined).number("unequal_weights", unequal)
        .number("weights_matter", weightsMatter).number("coverings", coverings).number("differences", d.n).text("first", d.first).print();
    return d.n;
}

int main(int argc, char** argv) {
    return run(argc, argv, 3, "u1_gains <IN> <OUT>", [](const fs::path& in, const fs::path& out) {
#if defined(OPT_EVAL) && defined(OPT_ULIST)
        const int methods = 3;
#else
        const int methods = 1;                   // the plain program has one method
#endif
        i64 n = 0;
        for (const char* rule : {"c8", "u1", "u0", "f0.01", "g0.2"}) {
            for (int g = 0; g < methods; ++g) {
                n += one<3>(C57, 137, rule, g, in, out);
                n += one<3>(C65, 83, rule, g, in, out);
                n += one<3>(C26, 130, rule, g, in, out);
            }
            n += one<2>(C13, 13, rule, 0, in, out);
        }
        Line().text("test", "U1").text("end", "yes").number("differences", n).print();
        return n != 0;
    });
}
