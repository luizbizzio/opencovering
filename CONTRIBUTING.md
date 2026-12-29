# Contributing to OpenCovering

Contributions are welcome: bug reports, tests on other systems and compilers, faster code, better documents and new ideas for the
search. Everyone who takes part follows the [Code of Conduct](CODE_OF_CONDUCT.md).

## Where to start

| You want to | Use |
|---|---|
| report a bug or a wrong result | an [issue](https://github.com/luizbizzio/opencovering/issues) |
| propose a larger change | an issue first, so that we agree on it before you spend time |
| send a small correction | a pull request |
| report a vulnerability | the private way in [SECURITY.md](SECURITY.md), not an issue |

**A good bug report has** the version, the operating system and processor, the full command, the seed, what you expected and what
happened. Attach `log.jsonl` if you can. It can hold folder names of your computer, so read it first.

## Did you find a covering?

It is yours. Submit it under your own name to the [Covering Repository](https://coveringrepository.com/), not here.

1. Check it with the two programs that share no code with the search:

   ```text
   python tests/verification/verify.py V K T FILE
   python tests/verification/check_pairs.py V K FILE     (T = 3)
   python tests/verification/check_t2.py V K FILE        (T = 2)
   ```

2. Compare it with the value that the site shows on that day.
3. If OpenCovering found it, a note such as "Found with OpenCovering" helps others to find the program.

## Changes of the code

- **Build and tests:** see [README.md](README.md) and [tests/README.md](tests/README.md). Say in the pull request which tests you
  ran, on which system, and what failed.
- **The moves of the search are a promise.** The same version, input, options and seed with one worker and a step limit must give the
  same result. If your change alters the moves, say so clearly. It then needs new reference results.
- **Claims of speed need numbers:** both versions on the same computer, several runs in alternating order, all results shown.
- **A better search needs a comparison:** several cells, several seeds, the same time for both versions, and also the cells where it
  is worse.
- No new dependency without an issue first. The program uses only the C++ standard library and the system.
- Keep the verifiers independent of the search code and of each other.
- One subject for each pull request, with a short commit message in English.

## Code of other people and AI tools

- Send only what you may license. Name every program, paper or data set that you used, with its licence.
- AI tools are allowed. Say which one took part and for what. You are responsible for what you send, and you must have read and
  tested it.

## Licence of contributions

By contributing you agree that your contribution is released under the licence of this project,
[GPL-3.0-or-later](LICENSE), with the additional term in [NOTICE.md](NOTICE.md). Changes to a file listed there under other terms stay
under the terms of that file. You keep your copyright, and you are credited by name.
