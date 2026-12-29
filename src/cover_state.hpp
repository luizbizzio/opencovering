// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Luiz Bizzio
// Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
// Incremental state of a candidate covering: v points, blocks of size k, strength T (2 or 3).
//
// For every T-subset ("cell") we keep the number of blocks containing it, the XOR of their ids
// (which is the unique owner when the count is one) and a weight. For every (block, point) seat we
// keep loss[block][point] = total weight of cells owned only by that block and containing the point,
// i.e. exactly what becomes uncovered when the point leaves the block. Uncovered cells are a dense
// vector with positions, so everything a move needs is O(1) or O(#uncovered).
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>
#include "files.hpp"
#ifdef _MSC_VER
#include <intrin.h>
#endif
#include <immintrin.h>

using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using i32 = int32_t;
using i64 = int64_t;

inline int popcnt(u64 x) {
#ifdef _MSC_VER
    return (int)__popcnt64(x);
#else
    return __builtin_popcountll(x);
#endif
}
inline int ctz(u64 x) {
#ifdef _MSC_VER
    unsigned long i;
    _BitScanForward64(&i, x);
    return (int)i;
#else
    return __builtin_ctzll(x);
#endif
}

struct Mask {
    u64 w[2] = {0, 0};
    void set(int p) { w[p >> 6] |= 1ull << (p & 63); }
    void clear(int p) { w[p >> 6] &= ~(1ull << (p & 63)); }
    bool has(int p) const { return w[p >> 6] >> (p & 63) & 1; }
    bool operator==(const Mask&) const = default;
    auto operator<=>(const Mask&) const = default;
};

struct Rng {  // xoshiro256**, seeded with splitmix64; four words of state, trivially checkpointable
    u64 s[4];
    explicit Rng(u64 seed = 1) {
        for (auto& x : s) {
            u64 z = (seed += 0x9e3779b97f4a7c15ull);
            z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
            z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
            x = z ^ (z >> 31);
        }
    }
    static u64 rotl(u64 x, int k) { return (x << k) | (x >> (64 - k)); }
    u64 next() {
        u64 r = rotl(s[1] * 5, 7) * 9, t = s[1] << 17;
        s[2] ^= s[0]; s[3] ^= s[1]; s[1] ^= s[2]; s[0] ^= s[3]; s[2] ^= t; s[3] = rotl(s[3], 45);
        return r;
    }
    u32 below(u32 n) { return (u32)(((next() >> 32) * n) >> 32); }
};

constexpr int MAXV = 128, MAXK = 32;
using Block = std::vector<u8>;   // sorted zero-based points
using Cover = std::vector<Block>;

struct Cell {
    u16 cnt;
    u16 own;
    i32 w;
};

template <int T>
struct State {
    static_assert(T == 2 || T == 3);
    static constexpr i32 WMAX = 1 << 20;

    int v, k, b = 0, stride, words, cap;
    u32 ncells;
    u64 th = 0xcbf29ce484222325ull;   // stage 6: FNV-1a over every change of the blocks (trajectory fingerprint)
    void mix(u64 x) { for (int s = 0; s < 64; s += 8) { th ^= (x >> s) & 0xff; th *= 0x100000001b3ull; } }
    void mixRow(const u8* P, int n) { u64 h = 0; for (int j = 0; j < n; ++j) h = h * 131 + P[j] + 1; mix(h); }
    u32 c2[MAXV + 1], c3[MAXV + 1];
    std::vector<Cell> cell;
    std::vector<i32> upos;
    std::vector<u32> unc;
    std::vector<u32> heavy;    // v3: exactly the cells with w > 1, in no particular order
    std::vector<u8> tp;        // 4 bytes per cell: its points
    std::vector<u8> pts;       // MAXK bytes per block: sorted points
    std::vector<Mask> mask;
    std::vector<i32> loss;     // stride entries per block
    std::vector<u64> inc;      // words per point: which blocks contain it
    i32 ucnt[MAXV];            // number of uncovered cells containing each point
#ifdef OPT_ULIST
    // phase 3, O1: for each point, the uncovered cells containing it (any order), and each cell's slot in the lists
    // of its T points. ucnt[p] == ulist[p].size() always.
    std::vector<u32> ulist[MAXV];
    std::vector<i32> uslot;    // T entries per cell
#endif

    State(int v_, int k_, int cap_) : v(v_), k(k_), cap(cap_) {
        if (!(v <= MAXV && k <= MAXK && k >= T && v >= k)) throw std::runtime_error("unsupported parameters");
        if (cap < 1 || cap > 65535) throw std::runtime_error("unsupported number of blocks");
        for (u32 n = 0; n <= MAXV; ++n) {
            c2[n] = n * (n - (n > 0)) / 2;
            c3[n] = n < 3 ? 0 : (u32)((u64)n * (n - 1) * (n - 2) / 6);
        }
        ncells = T == 3 ? c3[v] : c2[v];
        stride = (v + 15) & ~15;
        words = (cap + 63) / 64;
        cell.resize(ncells);
        upos.resize(ncells);
#ifdef OPT_ULIST
        uslot.assign((size_t)ncells * T, -1);
#endif
        unc.reserve(ncells);
        tp.assign((size_t)ncells * 4, 0);
        u32 r = 0;
        if constexpr (T == 3) {
            for (int c = 0; c < v; ++c) for (int q = 0; q < c; ++q) for (int p = 0; p < q; ++p, ++r) {
                u8* x = &tp[(size_t)r * 4]; x[0] = (u8)p; x[1] = (u8)q; x[2] = (u8)c;
            }
        } else {
            for (int q = 0; q < v; ++q) for (int p = 0; p < q; ++p, ++r) {
                u8* x = &tp[(size_t)r * 4]; x[0] = (u8)p; x[1] = (u8)q;
            }
        }
        pts.resize((size_t)cap * MAXK);
        mask.resize(cap);
        loss.resize((size_t)cap * stride);
        inc.resize((size_t)v * words);
        clear(true);
    }

    void clear(bool resetWeights) {
        mix(5ull << 56);
        b = 0;
        std::fill(pts.begin(), pts.end(), 0);
        unc.clear();
        std::fill(std::begin(ucnt), std::end(ucnt), 0);
#ifdef OPT_ULIST
        for (auto& l : ulist) l.clear();
#endif
        for (u32 r = 0; r < ncells; ++r) {
            cell[r].cnt = 0; cell[r].own = 0;
            if (resetWeights) cell[r].w = w0;
            addUnc(r);
        }
        if (resetWeights) heavy.clear();
        std::fill(loss.begin(), loss.end(), 0);
        std::fill(inc.begin(), inc.end(), 0);
    }

    void load(const Cover& c, bool resetWeights = true) {
        if ((int)c.size() > cap) throw std::runtime_error("too many blocks for this state");
#ifdef OPT_BULK
        std::vector<u8> rows;
        for (auto& blk : c) rows.insert(rows.end(), blk.begin(), blk.end());
        rebuild(rows.data(), (int)c.size(), resetWeights);
#else
        clear(resetWeights);
        for (auto& blk : c) push(blk.data());
#endif
    }
    // clear(resetWeights) followed by push() of nb rows of k points. Phase 3, O7 (OPT_BULK): the same final state,
    // including the order of the uncovered list, which the bulk path obtains by replaying only the list operations of
    // push(); loss rows, point counts and point lists are then built once from the final counts.
    void rebuild(const u8* rows, int nb, bool resetWeights) {
        if (nb > cap) throw std::runtime_error("too many blocks for this state");
#ifndef OPT_BULK
        clear(resetWeights);
        for (int i = 0; i < nb; ++i) push(rows + (size_t)i * k);
#else
        mix(4ull << 56 | (u64)nb); for (int i = 0; i < nb; ++i) mixRow(rows + (size_t)i * k, k);
        b = 0;
        std::fill(pts.begin(), pts.end(), 0);
        std::fill(loss.begin(), loss.end(), 0);
        std::fill(inc.begin(), inc.end(), 0);
        unc.resize(ncells);
        for (u32 r = 0; r < ncells; ++r) {
            cell[r].cnt = 0; cell[r].own = 0;
            if (resetWeights) cell[r].w = w0;
            unc[r] = r; upos[r] = (i32)r;
        }
        if (resetWeights) heavy.clear();
        size_t n = ncells;
        for (int i = 0; i < nb; ++i) {
            const u8* P = rows + (size_t)i * k;
            int id = b++;
            std::memcpy(&pts[(size_t)id * MAXK], P, k);
            mask[id] = Mask{};
            for (int j = 0; j < k; ++j) { mask[id].set(P[j]); inc[(size_t)P[j] * words + (id >> 6)] |= 1ull << (id & 63); }
            cellsOf(P, k, [&](u32 r) {
                Cell& c = cell[r];
                if (c.cnt == 0) {   // remUnc: the last entry takes the hole
                    u32 l = unc[--n];
                    unc[upos[r]] = l; upos[l] = upos[r]; upos[r] = -1;
                }
                ++c.cnt; c.own ^= (u16)id;
            });
        }
        unc.resize(n);
        for (u32 r = 0; r < ncells; ++r) if (cell[r].cnt == 1) addLoss(cell[r].own, r, cell[r].w);
        std::fill(std::begin(ucnt), std::end(ucnt), 0);
#ifdef OPT_ULIST
        for (auto& l : ulist) l.clear();
#endif
        for (u32 r : unc) {
            for (int j = 0; j < T; ++j) ++ucnt[tp[(size_t)r * 4 + j]];
#ifdef OPT_ULIST
            for (int j = 0; j < T; ++j) {
                auto& l = ulist[tp[(size_t)r * 4 + j]];
                uslot[(size_t)r * T + j] = (i32)l.size();
                l.push_back(r);
            }
#endif
        }
#endif
    }
    Cover blocks() const {
        Cover c;
        for (int i = 0; i < b; ++i) c.emplace_back(&pts[(size_t)i * MAXK], &pts[(size_t)i * MAXK] + k);
        return c;
    }

    const u8* row(int blk) const { return &pts[(size_t)blk * MAXK]; }
    i32* lossRow(int blk) { return &loss[(size_t)blk * stride]; }
    const i32* lossRow(int blk) const { return &loss[(size_t)blk * stride]; }

    void addUnc(u32 r) {
        upos[r] = (i32)unc.size();
        unc.push_back(r);
        for (int j = 0; j < T; ++j) ++ucnt[tp[(size_t)r * 4 + j]];
#ifdef OPT_ULIST
        for (int j = 0; j < T; ++j) {
            auto& l = ulist[tp[(size_t)r * 4 + j]];
            uslot[(size_t)r * T + j] = (i32)l.size();
            l.push_back(r);
        }
#endif
    }
    void remUnc(u32 r) {
        u32 l = unc.back();
        unc[upos[r]] = l; upos[l] = upos[r];
        unc.pop_back(); upos[r] = -1;
        for (int j = 0; j < T; ++j) --ucnt[tp[(size_t)r * 4 + j]];
#ifdef OPT_ULIST
        for (int j = 0; j < T; ++j) {
            int p = tp[(size_t)r * 4 + j];
            auto& lst = ulist[p];
            i32 s = uslot[(size_t)r * T + j];
            u32 m = lst.back();
            lst[s] = m;
            if (m != r) {
                int jm = 0;
                while (tp[(size_t)m * 4 + jm] != p) ++jm;
                uslot[(size_t)m * T + jm] = s;
            }
            lst.pop_back();
            uslot[(size_t)r * T + j] = -1;
        }
#endif
    }
    void addLoss(int blk, u32 r, i32 d) {
        i32* L = lossRow(blk);
        const u8* x = &tp[(size_t)r * 4];
        L[x[0]] += d; L[x[1]] += d;
        if constexpr (T == 3) L[x[2]] += d;
    }
    void gainCell(u32 r, int blk) {
        Cell& c = cell[r];
        if (c.cnt == 0) { remUnc(r); addLoss(blk, r, c.w); }
        else if (c.cnt == 1) addLoss(c.own, r, -c.w);
        ++c.cnt; c.own ^= (u16)blk;
    }
    void loseCell(u32 r, int blk) {
        Cell& c = cell[r];
        --c.cnt; c.own ^= (u16)blk;
        if (c.cnt == 0) { addUnc(r); addLoss(blk, r, -c.w); }
        else if (c.cnt == 1) addLoss(c.own, r, c.w);
    }

    // f(rank) for every T-set {x} + (T-1)-subset of the n sorted points P (x not in P)
    template <class F>
    void cellsWith(const u8* P, int n, int x, F&& f) const {
        int m = 0;
        while (m < n && P[m] < x) ++m;
        if constexpr (T == 2) {
            for (int i = 0; i < m; ++i) f(c2[x] + P[i]);
            for (int i = m; i < n; ++i) f(c2[P[i]] + x);
        } else {
            for (int j = 1; j < m; ++j) { u32 base = c3[x] + c2[P[j]]; for (int i = 0; i < j; ++i) f(base + P[i]); }
            for (int j = m; j < n; ++j) {
                u32 base = c3[P[j]] + c2[x];
                for (int i = 0; i < m; ++i) f(base + P[i]);
                base = c3[P[j]] + x;
                for (int i = m; i < j; ++i) f(base + c2[P[i]]);
            }
        }
    }
    template <class F>
    void cellsOf(const u8* P, int n, F&& f) const {
        for (int m = T - 1; m < n; ++m) cellsWith(P, m, P[m], f);
    }

    void push(const u8* P) {
        int i = b++;
        mix(3ull << 56 | (u64)i); mixRow(P, k);
        std::memcpy(&pts[(size_t)i * MAXK], P, k);
        mask[i] = Mask{};
        for (int j = 0; j < k; ++j) { mask[i].set(P[j]); inc[(size_t)P[j] * words + (i >> 6)] |= 1ull << (i & 63); }
        cellsOf(P, k, [&](u32 r) { gainCell(r, i); });
    }

    void remove(int i) {  // the last block takes id i
        mix(2ull << 56 | (u64)i);
        const u8* P = row(i);
        cellsOf(P, k, [&](u32 r) { loseCell(r, i); });
        for (int j = 0; j < k; ++j) inc[(size_t)P[j] * words + (i >> 6)] &= ~(1ull << (i & 63));
        int l = b - 1;
        if (i != l) {
            const u8* Q = row(l);
            cellsOf(Q, k, [&](u32 r) { cell[r].own ^= (u16)(l ^ i); });
            for (int j = 0; j < k; ++j) {
                u64* w = &inc[(size_t)Q[j] * words];
                w[l >> 6] &= ~(1ull << (l & 63));
                w[i >> 6] |= 1ull << (i & 63);
            }
            std::memcpy(&pts[(size_t)i * MAXK], Q, MAXK);
            mask[i] = mask[l];
            std::copy(lossRow(l), lossRow(l) + stride, lossRow(i));
        }
        std::fill(lossRow(l), lossRow(l) + stride, 0);
        std::memset(&pts[(size_t)l * MAXK], 0, MAXK);  // unused slots stay zero so checkpoints are canonical
        --b;
    }

    void swapPoint(int i, int out, int in) {
        mix(1ull << 56 | (u64)i << 32 | (u64)out << 16 | (u64)in);
        u8* P = &pts[(size_t)i * MAXK];
        int j = 0;
        while (P[j] != out) ++j;
        for (; j + 1 < k; ++j) P[j] = P[j + 1];
#ifdef OPT_PREFETCH
        // phase 3, O4: the cell ranks first, with a prefetch of each cell, then the same updates in the same order
        u32 ro[(MAXK - 1) * (MAXK - 2) / 2 + MAXK], ri[(MAXK - 1) * (MAXK - 2) / 2 + MAXK];
        int no = 0, ni = 0;
        cellsWith(P, k - 1, out, [&](u32 r) { ro[no++] = r; _mm_prefetch((const char*)&cell[r], _MM_HINT_T0); });
        cellsWith(P, k - 1, in, [&](u32 r) { ri[ni++] = r; _mm_prefetch((const char*)&cell[r], _MM_HINT_T0); });
        for (int a = 0; a < no; ++a) loseCell(ro[a], i);
        for (int a = 0; a < ni; ++a) gainCell(ri[a], i);
#else
        cellsWith(P, k - 1, out, [&](u32 r) { loseCell(r, i); });
        cellsWith(P, k - 1, in, [&](u32 r) { gainCell(r, i); });
#endif
        for (j = k - 1; j > 0 && P[j - 1] > in; --j) P[j] = P[j - 1];
        P[j] = (u8)in;
        mask[i].clear(out); mask[i].set(in);
        inc[(size_t)out * words + (i >> 6)] &= ~(1ull << (i & 63));
        inc[(size_t)in * words + (i >> 6)] |= 1ull << (i & 63);
    }

    // unweighted number of cells covered only by block i
    int privateCount(int i) const {
#ifdef OPT_PRIVSUM
        // phase 3, O5: while every weight is 1 (heavy list empty), L[p] counts the private cells of block i through p,
        // and each private cell has T points in the block, so the private count is sum_p L[p] / T exactly.
        if (heavy.empty()) {
            const i32* L = lossRow(i);
            const u8* P = row(i);
            i64 s = 0;
            for (int j = 0; j < k; ++j) s += L[P[j]];
            return (int)(s / ((i64)T * w0));
        }
#endif
        int n = 0;
        cellsOf(row(i), k, [&](u32 r) { n += cell[r].cnt == 1; });
        return n;
    }

    // v3: weights above 1 are listed, so halving touches only them instead of every cell, and loss is not computed again.
    // A cell of weight 1 keeps weight 1, and loss is a sum over cells of count one, so correcting it by the change
    // of weight gives the same numbers.
    i32 bump(u32 r) {
        i32 w = ++cell[r].w;
        if (w == w0 + 1) heavy.push_back(r);
        return w;
    }
    // stage 5: a raise by inc >= 1. A cell enters the heavy list when it leaves w0, as in bump().
    i32 bumpBy(u32 r, i32 inc) {
        i32 old = cell[r].w;
        cell[r].w = old + inc;
        if (old == w0) heavy.push_back(r);
        return old + inc;
    }
    // stage 5 (--level-wls2): set the weight of uncovered cells back to w0. They have count 0, so loss is unchanged.
    void resetUncoveredWeights() {
        for (u32 r : unc) cell[r].w = w0;
        rebuildHeavy();
    }
    void rebuildHeavy() {
        heavy.clear();
        for (u32 r = 0; r < ncells; ++r) if (cell[r].w > w0) heavy.push_back(r);
    }
    i32 w0 = 1;                // stage 3, A1: weight of every cell after a reset; halving is only defined for 1
    u64 halvings = 0;          // phase 3: number of calls to halveWeights (statistics only)
    void halveWeights() {
        ++halvings;
        if (w0 != 1) throw std::runtime_error("weights reached --wcap; --w0 above 1 needs a larger --wcap");
        size_t n = 0;
        for (u32 r : heavy) {
            Cell& c = cell[r];
            i32 old = c.w;
            c.w = old / 2;  // old >= 2
            if (c.cnt == 1) addLoss(c.own, r, c.w - old);
            if (c.w > 1) heavy[n++] = r;
        }
        heavy.resize(n);
    }

    // Recompute everything the slow way and compare. Throws on any mismatch.
    void audit() const {
        std::vector<u32> cnt(ncells, 0), own(ncells, 0);
        auto fail = [](const char* m) { throw std::runtime_error(std::string("audit failed: ") + m); };
        for (int i = 0; i < b; ++i) {
            for (int j = 0; j < k; ++j) {
                if (row(i)[j] >= v || (j && row(i)[j] <= row(i)[j - 1])) fail("block not sorted or out of range");
                if (!mask[i].has(row(i)[j])) fail("mask");
            }
            if (popcnt(mask[i].w[0]) + popcnt(mask[i].w[1]) != k) fail("mask size");
        }
        std::vector<i64> L((size_t)b * stride, 0);
        std::vector<int> uc(MAXV, 0);
        size_t nu = 0;
        u64 total = 0;
        for (u32 r = 0; r < ncells; ++r) {
            const u8* x = &tp[(size_t)r * 4];
            u32 c = 0, o = 0;
            for (int i = 0; i < b; ++i) {
                bool in = true;
                for (int j = 0; j < T; ++j) in = in && mask[i].has(x[j]);
                if (in) { ++c; o ^= i; }
            }
            total += c;
            if (c != cell[r].cnt || o != cell[r].own) fail("count or owner");
            if (cell[r].w < 1) fail("weight");
            if (c == 1) for (int j = 0; j < T; ++j) L[(size_t)o * stride + x[j]] += cell[r].w;
            if (c == 0) {
                ++nu;
                for (int j = 0; j < T; ++j) ++uc[x[j]];
                if (upos[r] < 0 || unc[upos[r]] != r) fail("uncovered position");
            } else if (upos[r] != -1) fail("stale uncovered position");
        }
        if (nu != unc.size()) fail("uncovered size");
#ifdef OPT_ULIST
        for (int p = 0; p < v; ++p) {
            if ((i32)ulist[p].size() != uc[p]) fail("ulist size");
            for (size_t s = 0; s < ulist[p].size(); ++s) {
                u32 r = ulist[p][s];
                if (cell[r].cnt != 0) fail("ulist holds a covered cell");
                int j = 0;
                while (j < T && tp[(size_t)r * 4 + j] != p) ++j;
                if (j == T || uslot[(size_t)r * T + j] != (i32)s) fail("ulist slot");
            }
        }
#endif
        size_t nh = 0;
        for (u32 r = 0; r < ncells; ++r) nh += cell[r].w > w0;
        std::vector<u32> hs = heavy;
        std::sort(hs.begin(), hs.end());
        if (nh != hs.size() || std::adjacent_find(hs.begin(), hs.end()) != hs.end()) fail("heavy list");
        for (u32 r : hs) if (cell[r].w <= w0) fail("heavy list entry");
        if (total != (u64)b * (T == 3 ? (u64)k * (k - 1) * (k - 2) / 6 : (u64)k * (k - 1) / 2)) fail("incidences");
        for (size_t i = 0; i < L.size(); ++i) if (L[i] != loss[i]) fail("loss cache");
        for (int p = 0; p < v; ++p) {
            if (uc[p] != ucnt[p]) fail("ucnt");
            for (int i = 0; i < words * 64; ++i) {
                bool in = inc[(size_t)p * words + (i >> 6)] >> (i & 63) & 1;
                if (in != (i < b && mask[i].has(p))) fail("incidence bitset");
            }
        }
    }
};

// phase 3, O6: the same direct check with incidence bitsets built here from the block list (still independent of
// State): a t-set is covered iff the AND of its points' bitsets is not zero. Returns the same value as the scan below.
inline i64 bitsetUncovered(const Cover& c, int v, int k, int t) {
    const int W = ((int)c.size() + 63) / 64;
    std::vector<u64> inc((size_t)v * std::max(W, 1), 0);
    for (size_t i = 0; i < c.size(); ++i) {
        if ((int)c[i].size() != k) return -1;
        Mask x;
        for (int p : c[i]) { if (p >= v || x.has(p)) return -1; x.set(p); inc[(size_t)p * W + (i >> 6)] |= 1ull << (i & 63); }
    }
    std::vector<u64> ab(std::max(W, 1));
    i64 missing = 0;
    for (int a = 0; a < v; ++a) for (int q = a + 1; q < v; ++q) {
        bool any = false;
        for (int w = 0; w < W; ++w) { ab[w] = inc[(size_t)a * W + w] & inc[(size_t)q * W + w]; any |= ab[w] != 0; }
        if (t == 2) { missing += !any; continue; }
        if (!any) { missing += v - q - 1; continue; }
        for (int r = q + 1; r < v; ++r) {
            const u64* z = &inc[(size_t)r * W];
            bool ok = false;
            for (int w = 0; w < W && !ok; ++w) ok = (ab[w] & z[w]) != 0;
            missing += !ok;
        }
    }
    return missing;
}

// Direct check used before anything is written as a covering; independent of State's bookkeeping.
inline i64 naiveUncovered(const Cover& c, int v, int k, int t) {
    std::vector<Mask> m;
    for (auto& blk : c) {
        Mask x;
        for (int p : blk) { if (p >= v || x.has(p)) return -1; x.set(p); }
        if ((int)blk.size() != k) return -1;
        m.push_back(x);
    }
    i64 missing = 0;
    for (int a = 0; a < v; ++a) for (int q = a + 1; q < v; ++q) {
        if (t == 2) {
            bool ok = false;
            for (auto& x : m) if (x.has(a) && x.has(q)) { ok = true; break; }
            missing += !ok;
        } else for (int r = q + 1; r < v; ++r) {
            bool ok = false;
            for (auto& x : m) if (x.has(a) && x.has(q) && x.has(r)) { ok = true; break; }
            missing += !ok;
        }
    }
    return missing;
}

// The text of a file as a block list. `path` is only used in messages.
inline Cover parseCover(std::string s, const std::string& path, int v, int k) {
    Cover c;
    Block cur;
    s.push_back('\n');
    for (size_t i = 0; i < s.size();) {
        char ch = s[i];
        if (ch >= '0' && ch <= '9') {
            int x = 0;
            while (i < s.size() && s[i] >= '0' && s[i] <= '9' && x < 100000) x = x * 10 + (s[i++] - '0');
            if (x < 1 || x > v) throw std::runtime_error(path + ": point out of range");
            cur.push_back((u8)(x - 1));
            continue;
        }
        if (ch == '\n' && !cur.empty()) {
            std::sort(cur.begin(), cur.end());
            if ((int)cur.size() != k || std::adjacent_find(cur.begin(), cur.end()) != cur.end())
                throw std::runtime_error(path + ": bad block at row " + std::to_string(c.size() + 1));
            c.push_back(cur);
            cur.clear();
        } else if (ch != '\n' && ch != '\r' && ch != ' ' && ch != '\t' && ch != ',') {
            throw std::runtime_error(path + ": unexpected character");
        }
        ++i;
    }
    return c;
}

inline Cover readCover(const std::string& path, int v, int k) { return parseCover(readFile(toPath(path), path), path, v, k); }

inline std::string coverText(Cover c) {
    std::sort(c.begin(), c.end());
    std::string s;
    for (auto& blk : c) for (size_t j = 0; j < blk.size(); ++j) s += std::to_string(blk[j] + 1) + (j + 1 < blk.size() ? ' ' : '\n');
    return s;
}
