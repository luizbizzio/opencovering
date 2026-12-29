# Build, platforms and variants

Details moved here from the README on 2026-12-29, for version 1.0.0. Written by Claude Opus 5.5 at the author's request.

## Build

Windows, in the "x64 Native Tools" prompt of Visual Studio 2022, in the folder of this repository. `<BUILD>` is a new folder outside of it:

```text
cmake -S . -B <BUILD> -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build <BUILD>
```

Linux (x86-64), with GCC or Clang, CMake and Ninja:

```sh
cmake -S . -B <BUILD> -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++
cmake --build <BUILD>
```

Use `-DCMAKE_CXX_COMPILER=clang++` for Clang.

**The result** is `opencovering` (plain) and `opencovering_fast` (optimized), with `.exe` on Windows. The program records the commit and a hash of its sources, and prints them in its log. The release files contain the same two programs, built by `.github/workflows/release-files.yml`.

**Tested compilers:** MSVC 19.44 (Visual Studio 2022) on Windows 11; GCC 15.2 and Clang 21.1 on Ubuntu 26.04 in WSL 2; on the runners of GitHub Actions also MSVC on Windows Server 2022, GCC 13.3 and Clang 18.1 on Ubuntu 24.04, and GCC 12 on Ubuntu 22.04 for the Linux release files.

## For other computers (the default)

- **Processor:** x86-64 of the level x86-64-v3: AVX2, FMA, BMI1, BMI2, F16C, MOVBE, LZCNT and the other instructions of that level. Without one of them the program stops at once with an error that names the missing instructions, instead of crashing. This check is compiled for the basic x86-64 level (`src/cpu_check.cpp`) and runs before anything else.
- **Windows:** the runtime library is linked into the program; no Visual C++ package is needed. The programs need only `KERNEL32.dll`.
- **Linux:** libstdc++ and libgcc are linked into the programs (`-static-libstdc++ -static-libgcc`), which the GCC Runtime Library Exception allows; the C library (glibc) stays a shared library of the system, so no part of it is distributed. A program needs a glibc at least as new as that of the computer that built it: the release files are built on Ubuntu 22.04, the oldest runner of GitHub Actions that is still supported, and need glibc 2.35 or later. Until the review of 1.0.0 (2026-12-29) the Linux programs were linked statically, glibc included.
- **Options:** `-DOPENCOVERING_ARCH=native` builds with GCC or Clang for the processor of the building computer only, without the check. `-DOPENCOVERING_STATIC=OFF` links also the C++ runtime (libstdc++ and libgcc, or on Windows the Visual C++ runtime) as shared libraries.
- **Floating point:** GCC and Clang build with `-ffp-contract=off`, so that annealing and forgetting round as with MSVC.

## Plain and optimized

In every tested run, plain and optimized made the same moves and wrote the same covering files, but their `traj_hash_per_worker` differs. This is tested, not proven for every option and cell. The hash also records how a set of blocks is loaded: the plain variant records one mark for the cleared state and one per block, the optimized one (option `OPT_BULK`) one mark for the whole load. The state after the load is the same. Checked on 2026-12-28 in eight fixed runs: without `OPT_BULK`, or with its load recorded as in the plain variant, the optimized variant gives the hash of the plain one. So compare hashes only between programs of the same variant.

## Windows and Linux

Windows and Linux gave the same moves in every tested run: eight fixed runs with one worker and `--max-steps` (weighted search with four portfolios, annealing for t = 2 and t = 3) gave the same trajectory hash, steps and covering files with MSVC, GCC and Clang, in each variant. The same held on the runners of GitHub Actions, computers of other owners, on 2026-12-28: Windows Server 2022 and Ubuntu 24.04, on AMD EPYC 7763, AMD EPYC 9V74 and Intel Xeon Platinum 8573C processors. The workflow `.github/workflows/tests.yml` compares them again on every run.

**Annealing** uses `log` and `pow` of the C library, so on Linux it depends on the glibc of the system; tested equal: the glibc versions of Ubuntu 22.04 to 26.04 in the fixed runs. **A resume of annealing** is refused when `log` or `pow` give other numbers than in the session that saved the state (field `numerics`). The fingerprint covers the temperatures of the first 2^30 proposals after a cooling cycle, and so every run with `--stall` up to that number; section 3.1 of [CHECKPOINT_FORMAT.md](CHECKPOINT_FORMAT.md) gives the limit. The field `math_library` names the runtime (`UCRT` on Windows, `glibc` on Linux) only as information. See section 3.1 of [CHECKPOINT_FORMAT.md](CHECKPOINT_FORMAT.md).
