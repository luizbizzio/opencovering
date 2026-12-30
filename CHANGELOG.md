# Changelog

## 1.0.0

The public version of OpenCovering for Windows and Linux on x86-64 processors of the level x86-64-v3 (AVX2), prepared on 2026-12-29.

- **What it does:** searches for small covering designs C(v, k, t) with t = 2 or 3, from a known covering, from random blocks or from a covering on one more point, with independent workers, and writes each new smallest covering to a file.
- **What it offers:** a live screen on a terminal and plain output for scripts; a log with every option, the hashes of the input files and the result; a clean stop with Ctrl+C and a resume from the saved state; a speed test (`bench`); a Markdown or HTML report (`tools/report.py`); three verifiers that share no code with the search.
- **Run folders:** each search needs a new folder; a folder with a log is refused, and the program deletes its own temporary files (`*.tmp`) there.
- **Release files:** one archive for Windows and one for Linux (glibc 2.35 or later), each with a SHA-256 file. They also hold the start generator `starts/` (it needs numpy and numba).
- **Repeatable:** the same version, input, options and seed, with one worker and `--max-steps`, give the same moves. Eight fixed runs gave the same results on Windows and Linux, also on GitHub Actions.
- **Corrections before the release:** after AI reviews of the public copy (2026-12-29): `--seconds` also holds while coverings follow each other without a move; `help`, `--help`, `-h` and `--version`; a resume with another option names it; a `--dir` that is a file is refused as such. The moves of the search did not change.
- **Known limits:** tested on one computer and on the runners of GitHub Actions only; not on macOS, ARM, older Linux systems or a processor without AVX2; the speed of 1.0.0 was not measured; only AI systems reviewed the program, no person; a covering proves an upper bound only. Full list: [docs/USAGE.md](https://github.com/luizbizzio/opencovering/blob/main/docs/USAGE.md), section 5.
- **AI help:** written mainly with Anthropic Claude, directed by the author; [ATTRIBUTION.md](ATTRIBUTION.md) lists who did what.

The development notes of 1.0.0 are kept in the private archive ([docs/HISTORY.md](https://github.com/luizbizzio/opencovering/blob/main/docs/HISTORY.md)).

## 0.1.0

Never published. Under the name CovSearch, it is the program of the 17 entries in [docs/RECORDS_BY_ENGINE.md](https://github.com/luizbizzio/opencovering/blob/main/docs/RECORDS_BY_ENGINE.md).
