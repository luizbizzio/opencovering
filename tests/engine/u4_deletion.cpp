// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Luiz Bizzio
// Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
// U4 (ASTRA-N1-01): point deletion from a parent in which the drawn point lies in every block. Start only, no move.
//
// Parent: (6,4,3) with 10 blocks, point 1 together with each triple of the other five points. If point 1 is drawn, no block
// can be dropped, and until 6c Worker::freshStart() read the first entry of an empty list. The normal build has no defined behaviour
// here, so this program is built with the checked library: with such an engine it must report the access on the error output and end the
// program with code 0xC0000409. From 6d on it must end normally: another point is drawn. (A failed check of the C++ library calls _invoke_watson() directly, not the handler of check.hpp.)
// A run that is ended by the watchdog does not count as "defect shown".
#include "check.hpp"
using namespace test;

int main(int argc, char** argv) {
    return run(argc, argv, 4, "u4_deletion_checked <IN> <OUT> <SEED>", [&](const fs::path&, const fs::path&) {
        Config cfg;                              // target 5: all five blocks of (5,4,3). Its minimum is 4
        cfg.v = 5; cfg.k = 4; cfg.t = 3; cfg.start = 5; cfg.target = 5; cfg.init = "pad"; cfg.wcap = 8; cfg.localMin = true;
        cfg.seed = std::stoull(argv[3]);
        Cover parent;
        for (int a = 1; a < 6; ++a) for (int b = a + 1; b < 6; ++b) for (int c = b + 1; c < 6; ++c) parent.push_back({(u8)0, (u8)a, (u8)b, (u8)c});
        Recount<3> own(6);
        own.count(parent);
        if (parent.size() != 10 || own.uncovered) throw std::runtime_error("the parent is not a covering with 10 blocks");
        cfg.parents.push_back(parent);
        Shared shared;
        Worker<3> w(cfg, shared, 0);
        Rng copy = w.rng;                        // the two draws that freshStart() will make first: parent, point
        copy.below(1);
        const int point = (int)copy.below(6);
        Line().text("test", "U4").number("seed", (i64)cfg.seed).number("drawn_point", point + 1).text("in_every_block", point == 0 ? "yes" : "no").print();
        line("start begins");
        w.freshStart();
        line("start ends");
        w.st.audit();
        Differences d;
        Recount<3> child(5);
        child.attach(w.st);
        child.compare(w.st, d, "after the start");
        Line().text("test", "U4").text("end", "yes").number("blocks", w.st.b).number("differences", d.n).text("first", d.first).print();
        return d.n != 0;
    });
}
