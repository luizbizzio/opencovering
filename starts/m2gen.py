"""Stage 5 (Opus 5.5): weightings of PG(3,q) with a prescribed number M2 of doubled points (proposal G1), and the
phase-2 generator for comparison. A weighting gives every point 0, 1 or 2 copies, V copies in all, every plane at most K;
padding each plane of weight >= 3 to K labels gives a (V,K,3) covering (tools/pg_seeds.py explains why).

  free generator  = the phase-2 one: annealing with a random cost power and a random reward per doubled point, then a
                    tabu repair that moves single copies (logic of tools/pg_seeds.py and research/phase2/scripts/pgw.py,
                    re-implemented here so that nothing is written next to those files);
  fixed-M2 (G1)   = the same annealing and the same cost, but only moves that keep M2: a single copy to an empty point,
                    or the doubled role from a point to a point of weight 1. The tabu repair uses the same two moves.
Nothing here looks at coverings found later: the only inputs are q, V, K, M2 and the random seed."""
import itertools, math, random
import numpy as np
from numba import njit

def field(q):
    if q in (4, 8):
        poly, e = {4: 0b111, 8: 0b1011}[q], {4: 2, 8: 3}[q]
        def mul(a, b):
            r = 0
            for i in range(e):
                if b >> i & 1: r ^= a << i
            for i in range(2 * e - 2, e - 1, -1):
                if r >> i & 1: r ^= poly << (i - e)
            return r
        return [[a ^ b for b in range(q)] for a in range(q)], [[mul(a, b) for b in range(q)] for a in range(q)]
    assert all(q % d for d in range(2, q)), q
    return [[(a + b) % q for b in range(q)] for a in range(q)], [[a * b % q for b in range(q)] for a in range(q)]

_G = {}
def geometry(q):
    """Point-plane incidence of PG(3,q) (planes = dual points), and the planes through each point."""
    if q not in _G:
        add, mul = field(q)
        pts = [p for p in itertools.product(range(q), repeat=4) if any(p) and next(x for x in p if x) == 1]
        I = np.zeros((len(pts), len(pts)), np.int8)
        for i, a in enumerate(pts):
            for j, b in enumerate(pts):
                d = 0
                for x, y in zip(a, b): d = add[d][mul[x][y]]
                I[i, j] = d == 0
        n = q * q + q + 1
        assert (I.sum(0) == n).all() and (I.sum(1) == n).all()
        on = np.array([np.nonzero(r)[0] for r in I], np.int64)        # planes through point p
        pl = np.array([np.nonzero(c)[0] for c in I.T], np.int64)      # points of plane l
        _G[q] = (I, on, pl)
    return _G[q]

def cost(V, K, power, pen=1.5):
    base = np.array([0.0 if s <= 2 else ((s - 2) / (K - 2)) ** power for s in range(2 * V + 2)])
    for s in range(K + 1, len(base)): base[s] = max(base[s], 1.0) + pen * (s - K) ** 1.5
    return base

@njit(cache=True)
def _anneal(on, w, cost, steps, seed, t0, t1, bonus, keep_m2):
    np.random.seed(seed)
    n = on.shape[0]; npl = n
    s = np.zeros(npl, np.int64)
    for p in range(n):
        for l in on[p]: s[l] += w[p]
    e = 0.0
    for l in range(npl): e += cost[s[l]]
    bestw, beste = w.copy(), e
    d = np.zeros(npl, np.int64)
    for it in range(steps):
        T = t0 * (t1 / t0) ** (it / steps)
        a, b = np.random.randint(n), np.random.randint(n)
        if a == b or w[a] == 0 or w[b] >= 2: continue
        if keep_m2 and (w[a] == 2) != (w[b] == 1): continue
        for l in on[a]: d[l] -= 1
        for l in on[b]: d[l] += 1
        de = 0.0
        for l in on[a]:
            if d[l] != 0: de += cost[s[l] + d[l]] - cost[s[l]]
        for l in on[b]:
            if d[l] != 0: de += cost[s[l] + d[l]] - cost[s[l]]
        if not keep_m2: de += bonus * ((w[a] == 2) - (w[b] == 1))
        if de <= 0 or np.random.random() < np.exp(-de / T):
            for l in on[a]: s[l] += d[l]; d[l] = 0
            for l in on[b]: s[l] += d[l]; d[l] = 0
            w[a] -= 1; w[b] += 1; e += de
            if e < beste - 1e-9: beste = e; bestw = w.copy()
        else:
            for l in on[a]: d[l] = 0
            for l in on[b]: d[l] = 0
    return bestw

@njit(cache=True)
def _repair(on, pl, w, K, max_moves, tenure, seed, keep_m2):
    """Tabu search on single-copy moves a -> b minimising the overload sum(max(0, s - K)); same rule as pgw.repair
    (best non-tabu move, a point that lost a copy may not regain one for `tenure` moves unless that gives a new best)."""
    np.random.seed(seed)
    n = on.shape[0]
    s = np.zeros(n, np.int64)
    for p in range(n):
        for l in on[p]: s[l] += w[p]
    tabu = np.zeros(n, np.int64)
    best_over = 1 << 60
    ga = np.zeros(n, np.int64); hb = np.zeros(n, np.int64); P = np.zeros((n, n), np.int64)
    for m in range(max_moves):
        over = 0
        for l in range(n): over += max(0, s[l] - K)
        if over == 0: return w, m
        best_over = min(best_over, over)
        for p in range(n):
            ga[p] = 0; hb[p] = 0
            for l in on[p]:
                ga[p] += s[l] > K; hb[p] += s[l] >= K
        P[:, :] = 0
        for l in range(n):
            if s[l] == K:
                for a in pl[l]:
                    for b in pl[l]: P[a, b] += 1
        bd = 1 << 60; na = -1; nb = -1; ties = 0
        for a in range(n):
            if w[a] == 0: continue
            for b in range(n):
                if b == a or w[b] >= 2: continue
                if keep_m2 and (w[a] == 2) != (w[b] == 1): continue
                dl = hb[b] - ga[a] - P[a, b]
                if tabu[b] > m and not (over + dl < best_over): continue
                if dl < bd: bd = dl; na = a; nb = b; ties = 1
                elif dl == bd:
                    ties += 1
                    if np.random.randint(ties) == 0: na = a; nb = b
        if na < 0: return w, -1
        w[na] -= 1; w[nb] += 1
        for l in on[na]: s[l] -= 1
        for l in on[nb]: s[l] += 1
        tabu[na] = m + tenure + np.random.randint(4)
    return w, -1

def sizes(q, w):
    I, _, _ = geometry(q)
    return I.T.astype(np.int64) @ w

def weighting(q, V, K, rng, m2=None, steps=600000, power=None, bonus=None, rmoves=3000, tenure=12):
    """m2=None: the phase-2 generator (random power and bonus). m2=int: G1, exactly m2 doubled points.
    Returns (w or None, info)."""
    I, on, pl = geometry(q)
    n = len(I)
    power = power if power is not None else rng.choice([0.7, 1.0, 1.4])
    if m2 is None:
        bonus = bonus if bonus is not None else rng.choice([0.0, 1.0, 2.5])
        w = np.zeros(n, np.int64); tot = 0                       # random start as in pg_seeds.anneal
        while tot < V:
            p = rng.randrange(n)
            if w[p] < 2: w[p] += 1; tot += 1
    else:
        if not 0 <= 2 * m2 <= V or V - m2 > n: return None, dict(power=power, m2=m2, why="impossible")
        bonus = 0.0
        perm = rng.sample(range(n), V - m2)
        w = np.zeros(n, np.int64); w[perm[:m2]] = 2; w[perm[m2:]] = 1
    w = _anneal(on, w, cost(V, K, power), steps, rng.randrange(2**31), 0.7, 0.03, bonus, m2 is not None)
    s = sizes(q, w)
    info = dict(power=power, bonus=bonus, m2_target=m2, over0=int(np.maximum(s - K, 0).sum()), moves=0)
    if s.max() > K:
        w, mv = _repair(on, pl, w.copy(), K, rmoves, tenure, rng.randrange(2**31), m2 is not None)
        info["moves"] = mv
        if mv < 0: return None, info
    s = sizes(q, w)
    assert s.max() <= K and w.sum() == V and (m2 is None or int((w == 2).sum()) == m2)
    return w, info

def blocks(q, w, V, K, rng):
    """Padded plane blocks on labels 1..V; planes of weight <= 2 dropped; duplicates merged."""
    I, _, pl = geometry(q)
    s = sizes(q, w); label, nxt = {}, 1
    for p in range(len(w)): label[p] = list(range(nxt, nxt + int(w[p]))); nxt += int(w[p])
    rows = set()
    for l in range(len(I)):
        if s[l] <= 2: continue
        blk = [x for p in pl[l] for x in label[p]]
        blk += rng.sample([x for x in range(1, V + 1) if x not in blk], K - len(blk))
        rows.add(tuple(sorted(blk)))
    return sorted(rows)

def features(q, w, V, K):
    s = sizes(q, w)
    tot = sum(math.comb(int(x), 3) for x in s)
    return dict(M2=int((w == 2).sum()), n_planes=int((s > 2).sum()), n_full=int((s == K).sum()),
                L=(tot - math.comb(V, 3)) // q, spec={int(i): int(c) for i, c in enumerate(np.bincount(s)) if c},
                free_seats=int(sum(K - x for x in s if x > 2)))
