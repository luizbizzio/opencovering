// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Luiz Bizzio
// Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
// Exact large-neighbourhood repair. No search uses it since phase 2, and the options for it are refused (N1-07). It is kept on purpose (R-09).
//
// Free a set F of r blocks. R = the T-sets covered by no block outside F (the uncovered ones, plus those
// that only blocks of F cover). Decide exactly, up to a node limit, whether s fresh blocks of size k can
// cover R. With s = r and uncovered sets present this repairs a near-covering; with s = r - 1 on a
// complete covering it removes a block. The search assigns each set of R to a block, growing the blocks'
// point sets, and always branches on the set with the fewest blocks that can still take it.
#pragma once
#include <array>
#include "cover_state.hpp"

struct ExactCover {
    int k, T, s;
    std::vector<std::array<u8, 4>> R;
    std::vector<Mask> m;
    std::vector<int> sz;
    u64 nodes = 0, limit = 0;

    static int pc(const Mask& x) { return popcnt(x.w[0]) + popcnt(x.w[1]); }
    int need(int j, const std::array<u8, 4>& x) const {
        int a = 0;
        for (int i = 0; i < T; ++i) a += !m[j].has(x[i]);
        return a;
    }
    bool go(std::vector<int>& open) {
        if (++nodes > limit) return false;
        std::vector<int> left;
        left.reserve(open.size());
        int bi = -1, bn = 1 << 30;
        for (int i : open) {
            int n = 0;
            bool inside = false, emptySeen = false;
            for (int j = 0; j < s && !inside; ++j) {
                int a = need(j, R[i]);
                if (a == 0) inside = true;
                else if (sz[j] + a <= k) {
                    if (sz[j] == 0) { if (!emptySeen) { emptySeen = true; ++n; } }
                    else ++n;
                }
            }
            if (inside) continue;
            if (n == 0) return false;
            left.push_back(i);
            if (n < bn) { bn = n; bi = i; }
        }
        if (left.empty()) return true;
        std::array<std::pair<int, int>, 64> order;
        int no = 0;
        bool emptySeen = false;
        for (int j = 0; j < s; ++j) {
            int a = need(j, R[bi]);
            if (sz[j] + a > k) continue;
            if (sz[j] == 0) { if (emptySeen) continue; emptySeen = true; }
            order[no++] = {a, j};
        }
        std::sort(order.begin(), order.begin() + no);
        for (int o = 0; o < no; ++o) {
            int j = order[o].second;
            Mask keep = m[j];
            int ks = sz[j];
            for (int i = 0; i < T; ++i) m[j].set(R[bi][i]);
            sz[j] = pc(m[j]);
            if (go(left)) return true;
            m[j] = keep;
            sz[j] = ks;
            if (nodes > limit) return false;
        }
        return false;
    }
    // true: m holds s blocks (possibly short of k points) covering R
    bool solve(u64 nodeLimit) {
        limit = nodeLimit;
        nodes = 0;
        m.assign(s, Mask{});
        sz.assign(s, 0);
        std::vector<int> open(R.size());
        for (size_t i = 0; i < R.size(); ++i) open[i] = (int)i;
        return go(open);
    }
};

template <int T>
struct ExactRepair {
    u64 tries = 0, hits = 0, filtered = 0, aborted = 0, nodes = 0;
    std::vector<u32> stamp;
    u32 epoch = 0;

    // Choose r blocks around the uncovered sets (or, on a covering, around a block with few private sets).
    std::vector<int> pick(const State<T>& st, int r, Rng& rng) {
        std::vector<int> F;
        std::vector<char> in(st.b, 0);
        Mask pts;
        if (!st.unc.empty()) {
            u32 c = st.unc[rng.below((u32)st.unc.size())];
            const u8* x = &st.tp[(size_t)c * 4];
            for (int i = 0; i < T; ++i) pts.set(x[i]);
            std::vector<int> near;
            for (int i = 0; i < st.b; ++i) {
                int h = 0;
                for (int j = 0; j < T; ++j) h += st.mask[i].has(x[j]);
                if (h == T - 1) near.push_back(i);
            }
            if (!near.empty()) { int a = near[rng.below((u32)near.size())]; F.push_back(a); in[a] = 1; }
        }
        if (F.empty()) { int a = (int)rng.below(st.b); F.push_back(a); in[a] = 1; }
        pts.w[0] |= st.mask[F[0]].w[0];
        pts.w[1] |= st.mask[F[0]].w[1];
        while ((int)F.size() < r) {
            // next: one of the three blocks sharing most points with what is already freed
            int best[3] = {-1, -1, -1}, bs[3] = {-1, -1, -1};
            for (int i = 0; i < st.b; ++i) if (!in[i]) {
                int o = popcnt(st.mask[i].w[0] & pts.w[0]) + popcnt(st.mask[i].w[1] & pts.w[1]);
                o = o * 8 + (int)rng.below(8);
                for (int q = 0; q < 3; ++q) if (o > bs[q]) {
                    for (int z = 2; z > q; --z) { bs[z] = bs[z - 1]; best[z] = best[z - 1]; }
                    bs[q] = o; best[q] = i;
                    break;
                }
            }
            int c = best[rng.below(3)];
            if (c < 0) c = best[0];
            if (c < 0) break;
            F.push_back(c);
            in[c] = 1;
            pts.w[0] |= st.mask[c].w[0];
            pts.w[1] |= st.mask[c].w[1];
        }
        return F;
    }

    // Try once; on success the state is changed (freed blocks replaced) and true is returned.
    // removeBlock(i) must remove block i (the last block takes id i); push must append a block.
    template <class Remove, class Push>
    bool attempt(State<T>& st, int r, int s, u64 nodeLimit, Rng& rng, Remove&& removeBlock, Push&& pushBlock) {
        ++tries;
        if (stamp.size() != st.ncells) stamp.assign(st.ncells, 0);
        if (++epoch == 0) { std::fill(stamp.begin(), stamp.end(), 0); epoch = 1; }
        std::vector<int> F = pick(st, r, rng);
        if ((int)F.size() != r) return false;
        ExactCover ec;
        ec.k = st.k; ec.T = T; ec.s = s;
        Mask need;
        auto add = [&](u32 c) {
            if (stamp[c] == epoch) return;
            stamp[c] = epoch;
            std::array<u8, 4> x{};
            for (int i = 0; i < T; ++i) { x[i] = st.tp[(size_t)c * 4 + i]; need.set(x[i]); }
            ec.R.push_back(x);
        };
        for (u32 c : st.unc) add(c);
        for (int f : F) st.cellsOf(st.row(f), st.k, [&](u32 c) {
            if (stamp[c] == epoch) return;
            int inF = 0;
            const u8* x = &st.tp[(size_t)c * 4];
            for (int g : F) {
                bool all = true;
                for (int i = 0; i < T; ++i) all = all && st.mask[g].has(x[i]);
                inF += all;
            }
            if (inF == st.cell[c].cnt) add(c);
        });
        if (ExactCover::pc(need) > s * st.k || (u64)ec.R.size() > (u64)s * st.c3[st.k] * (T == 3) + (u64)s * st.c2[st.k] * (T == 2)) {
            ++filtered;
            return false;
        }
        bool ok = ec.solve(nodeLimit);
        nodes += ec.nodes;
        if (!ok) { aborted += ec.nodes > nodeLimit; return false; }
        std::sort(F.begin(), F.end(), std::greater<int>());
        for (int f : F) removeBlock(f);
        for (int j = 0; j < s; ++j) {
            Mask b = ec.m[j];
            int n = ExactCover::pc(b);
            while (n < st.k) { int p = (int)rng.below(st.v); if (!b.has(p)) { b.set(p); ++n; } }
            u8 P[MAXK];
            int c = 0;
            for (int p = 0; p < st.v; ++p) if (b.has(p)) P[c++] = (u8)p;
            pushBlock(P);
        }
        if (!st.unc.empty()) throw std::runtime_error("internal error: exact repair left uncovered sets");
        ++hits;
        return true;
    }
};
