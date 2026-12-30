# Attribution

The statements below come from the author's research records (not public) and from the public repository `covering-designs`. The record of the import, with the commits it names, stays in the earlier, private history of this program ([docs/HISTORY.md](https://github.com/luizbizzio/opencovering/blob/main/docs/HISTORY.md)). Nothing is claimed as original.

## 1. WLS2

**Source:** W. van Staden, *covering-design-records*, <https://github.com/WynandVStaden/covering-design-records>, commit `9919be78ad91009d75e3f4af10c1e3c9117240ee`, MIT licence, "Copyright (c) 2026 Wynand van Staden".

**Credit:**

> The local search follows the weighted local search of wls2 by W. van Staden: focus on the heaviest of four sampled uncovered sets with noise, a tabu tenure of 7–10 steps on the removed point, and unit weight increments on uncovered sets. Our implementation differs in its shrinking step (a block drawn at random among the 8 with fewest private triples, where wls2 deletes one block of minimum count), in halving all weights whenever one reaches a configurable cap (`--wcap`, default 8, range 4 to 2^20), and in an optional local-minimum weight update and optional stall restarts. No code of wls2 is used.

This is the newest wording in the project records, from 2026-12-24. The original is in English and is quoted unchanged, except that its last words, "see LICENSE.md", are left out, because that file does not exist here. It was written for the published engine. The default values it names are the same in the imported source.

**Basis of "no code":** the project records, which rest on reading both programs side by side. No automatic comparison was made.

**Further ideas taken from the same project,** all off by default and written again for this engine:

| Option | Idea |
|---|---|
| `--level-wls2` | Change of level without rebuilding the state |
| `--abandon`, `--abandon-grow` | Giving up an attempt by budget or by growth, after `wlsm2big` |
| `--forget` | Growing weight increments, after `wlsm2big`, and after the smoothing of SAPS and PAWS |

A port of WLS2 exists in the author's research records (not public). It is derived code. **It was not imported and must stay out of this repository.**

## 2. Other methods and algorithms

| Used in the engine | Source |
|---|---|
| Random generator xoshiro256** with splitmix64 (`src/cover_state.hpp`) | Published algorithms of D. Blackman and S. Vigna, written again |
| Weights in local search | Known methods: breakout, SAPS, PAWS, RWLS |
| Preference for the block changed longest ago (`--tie-age`) | RWLS |
| Tabu search and incremental evaluation for coverings | Fadlaoui and Galinier, 2011 |
| Simulated annealing for coverings | Nurmela and Östergård |

The imported source files include only headers of the C++ standard library, of the compiler and of the Windows system, and each other.

**The start generator** (`starts/make_starts.py` and `starts/m2gen.py`, in the repository and in the release files) is not part of the engine. The planes of a projective space cover all triples of its points, a classical finite-geometry covering; deleting points and filling up the planes follows the induced coverings of D. M. Gordon, G. Kuperberg and O. Patashnik, *New constructions for covering designs*, J. Combin. Des. 3 (1995) 269–284, Sections III and IV. The copies of points (0, 1 or 2 per point), the annealing and the repair of the weights come from the author's research; no code of others is used. It needs numpy and numba, which are not part of OpenCovering and are not in the release files.

## 3. Files that are already public

| Files | Published in | Terms there |
|---|---|---|
| `tests/data/seed_57_13.txt`, `seed_65_17.txt`, `seed_76_17.txt` | `covering-designs` | CC BY 4.0 |
| `tests/verification/verify.py`, `check_pairs.py` | `covering-designs` | MIT |
| `CODE_OF_CONDUCT.md` | Contributor Covenant 2.0, adapted | CC BY 4.0 |

**The two verifiers differ from their copies in covering-designs** since the review of 1.0.0 (2026-12-29): `verify.py` never writes over a file with `--json` or `--canonical`, and `check_pairs.py` refuses impossible parameters and an empty file. The checks themselves are unchanged. The files stay under the MIT licence, and the copies in covering-designs were not changed. [NOTICE.md](NOTICE.md) gives the details.

These terms cover those files only. They do not extend to the engine. Their licence texts are in `LICENSES/`, and [NOTICE.md](NOTICE.md) lists the files. Everything else is under GPL-3.0-or-later (2026-12-28).

## 4. AI assistance

Parts of this software were written with AI coding tools, listed by role below. The author, Luiz Bizzio, directed the work. AI systems are not authors.

| Role | System, as recorded |
|---|---|
| Initial research (literature, mathematical analysis) and technical implementation specification, before the engine was written | Astra 6.3, **as stated by the author**. The project's session records cannot confirm it. Source: `AI_DISCLOSURE.md` in `covering-designs` |
| First engine: search state, exact filling, main program, build file | Claude Opus 5.6 (Anthropic) |
| Exact repair (`src/exact.hpp`) | Claude Opus 5.5 (Anthropic) |
| Later versions of the engine in the research records | Claude Opus 5.6 and Claude Opus 5.5. The records do not separate every part |
| The last of those versions, the one imported here: trajectory fingerprint, block ages in checkpoints, new options | Claude Opus 5.5 |
| Reviews that led to the fingerprint and to the block ages in checkpoints | Codex, as attributed in the project records. Model version not recorded |
| `verify.py` | Claude Opus 5.6 |
| `check_pairs.py` | Claude Opus 5.5 |
| Review of the public copy before the release of 1.0.0, with 20 findings, 2026-12-29 | Astra |
| Corrections after that review, including the changes of both verifiers | Claude Opus 5.5 |
| This import, and the texts `README.md`, `ATTRIBUTION.md` and the record of the import | Claude (Anthropic) |
| Rework of the engine after the import, up to version 0.1.0: all its changes, its tests, documents and results | Claude (Anthropic) |
| Four independent reviews of that rework, two at each of two points of the work. The texts are kept in the private archive of the program ([docs/HISTORY.md](https://github.com/luizbizzio/opencovering/blob/main/docs/HISTORY.md)) | Astra |
| Check of the review findings, of the last corrections and of the commit of version 0.1.0 | The AI reviewer of this project. The records here do not name its model |
| `starts/m2gen.py` | Claude Opus 5.5, as its first line says |
| `starts/make_starts.py` | Claude (Anthropic); its changes for the release files (2026-12-30) by Claude Opus 5.5 |

**Only AI systems reviewed the program,** and their reviews are not peer review. **No human review of the program is recorded.** The review texts are kept in the private archive ([docs/HISTORY.md](https://github.com/luizbizzio/opencovering/blob/main/docs/HISTORY.md)).

The two verifiers share no code with the engine or with each other.
