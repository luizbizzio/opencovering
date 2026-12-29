// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Luiz Bizzio
// Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
// U5 (ASTRA-N1-07): a checkpoint written with --w0 1 is loaded with --w0 4 and the same cap. No move.
//
// Today the file is accepted. The optimized program then divides by the wrong initial weight when it counts the private
// triples of a block. The plain program counts them directly. From step 4c on, both must refuse the file.
#include "check.hpp"
using namespace test;

int main(int argc, char** argv) {
    return run(argc, argv, 3, "u5_resume_w0 <IN> <OUT>", [](const fs::path& in, const fs::path& out) {
        Config first = fixedSize(C65, 84, in);
        first.wcap = 1 << 20;
        first.dir = (out / "run").string();
        if (!fs::create_directory(first.dir)) throw std::runtime_error("folder exists: run");
        Recount<3> own(65);
        auto wrong = [&](const State<3>& s) {    // blocks whose private count differs from the own count
            const Cover blocks = s.blocks();
            own.count(blocks);
            int n = 0;
            for (int i = 0; i < s.b; ++i) n += s.privateCount(i) != own.privateCount(blocks[i]);
            return n;
        };
        Shared shared;
        int before = -1, same = -1, other = -1;
        bool accepted = false;
        std::string message;
        {
            Worker<3> w(first, shared, 0);
            w.freshStart();
            before = wrong(w.st);
            w.save();
        }
        {
            Worker<3> w(first, shared, 0);       // control: the same options
            if (!w.load()) throw std::runtime_error("no checkpoint");
            same = wrong(w.st);
        }
        Config second = first;
        second.w0 = 4;
        {
            Worker<3> w(second, shared, 0);
            try { accepted = w.load(); }
            catch (const std::exception& e) { message = e.what(); }
            if (accepted) other = wrong(w.st);
        }
        message = message.substr(0, message.find(". Checkpoint: "));   // without the path
        Line().text("test", "U5").text("variant", variant()).text("accepted", accepted ? "yes" : "no").number("blocks", 84).number("wrong_before", before)
            .number("wrong_same_options", same).number("wrong_other_w0", other).text("message", message).print();
        Line().text("test", "U5").text("end", "yes").number("differences", before + same).print();
        return before + same != 0;
    });
}
