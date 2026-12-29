// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Luiz Bizzio
// Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
//
// Checks, before anything else of the program runs, that the processor has the instructions that main.cpp was compiled for
// (AVX2 and the other instructions of the level x86-64-v3). Without them the program would end with "illegal instruction".
// This file is compiled for the basic x86-64 level, without AVX: CMakeLists.txt gives the options for AVX2 only to main.cpp.
// Its check runs before the initializers of main.cpp: on Windows in the segment of the compiler (#pragma init_seg),
// on Linux as a constructor of priority 101. It writes one line to the error output and ends the program with code 1.
// Builds with -march=native (OPENCOVERING_ARCH=native) skip the check: they are meant only for the computer that built them.
#if defined(OPENCOVERING_CPU_CHECK)
#if defined(_MSC_VER)
#include <intrin.h>
#include <windows.h>
#elif defined(__x86_64__)
#include <unistd.h>
#include <cpuid.h>
#endif

namespace {

struct Missing { char text[160] = {}; int n = 0; void add(const char* s) { while (*s && n < 150) text[n++] = *s++; text[n++] = ' '; } };

#if defined(_MSC_VER)
void cpuid(unsigned leaf, unsigned sub, unsigned r[4]) { int x[4]; __cpuidex(x, (int)leaf, (int)sub); for (int i = 0; i < 4; ++i) r[i] = (unsigned)x[i]; }
unsigned long long xcr0() { return _xgetbv(0); }
#else
void cpuid(unsigned leaf, unsigned sub, unsigned r[4]) { __cpuid_count(leaf, sub, r[0], r[1], r[2], r[3]); }
unsigned long long xcr0() { unsigned a, d; __asm__ volatile("xgetbv" : "=a"(a), "=d"(d) : "c"(0)); return ((unsigned long long)d << 32) | a; }
#endif

void writeError(const char* s, int n) {
#if defined(_MSC_VER)
    DWORD w = 0;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), s, (DWORD)n, &w, nullptr);
#else
    while (n > 0) { const ssize_t w = write(2, s, (size_t)n); if (w <= 0) break; s += w; n -= (int)w; }
#endif
}

[[noreturn]] void stop(const Missing& m) {
    char line[400]; int n = 0;
    auto put = [&](const char* s) { while (*s && n < 390) line[n++] = *s++; };
    put("error: this program needs a processor with AVX2 (level x86-64-v3, most x86-64 processors since 2013-2015). Missing here: ");
    for (int i = 0; i + 1 < m.n && n < 390; ++i) line[n++] = m.text[i];
    put(". On Linux, a build from the sources with OPENCOVERING_ARCH=native runs on this computer.\n");
    writeError(line, n);
#if defined(_MSC_VER)
    ExitProcess(1);
#else
    _exit(1);
#endif
}

void check() {
    unsigned r[4];
    Missing m;
    cpuid(0, 0, r);
    const unsigned top = r[0];
    cpuid(1, 0, r);
    const unsigned c1 = r[2];
    const bool osxsave = c1 >> 27 & 1;
    if (!(c1 >> 28 & 1)) m.add("AVX");
    if (!(c1 >> 12 & 1)) m.add("FMA");
    if (!(c1 >> 29 & 1)) m.add("F16C");
    if (!(c1 >> 22 & 1)) m.add("MOVBE");
    if (!(c1 >> 23 & 1)) m.add("POPCNT");
    if (!(c1 >> 20 & 1)) m.add("SSE4.2");
    if (!osxsave || (xcr0() & 6) != 6) m.add("AVX-state-saving-by-the-system");
    unsigned b7 = 0;
    if (top >= 7) { cpuid(7, 0, r); b7 = r[1]; }
    if (!(b7 >> 5 & 1)) m.add("AVX2");
    if (!(b7 >> 3 & 1)) m.add("BMI1");
    if (!(b7 >> 8 & 1)) m.add("BMI2");
    cpuid(0x80000000u, 0, r);
    unsigned c81 = 0;
    if (r[0] >= 0x80000001u) { cpuid(0x80000001u, 0, r); c81 = r[2]; }
    if (!(c81 >> 5 & 1)) m.add("LZCNT");
#if defined(OPENCOVERING_CPU_CHECK_PRETEND)      // only for a test build: shows the message on a processor that has everything
    m.add("(pretended-for-a-test)");
#endif
    if (m.n > 0) stop(m);
}

#if defined(_MSC_VER)
#pragma warning(disable : 4074)      // "initializers put in compiler reserved initialization area": wanted here
#pragma init_seg(compiler)
struct Run { Run() { check(); } } run;
#else
__attribute__((constructor(101))) void run() { check(); }
#endif

}   // namespace
#endif
