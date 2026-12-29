// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Luiz Bizzio
// Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
// Opening and reading files, and texts in UTF-8. Safe writing: saving.hpp.
//
// Every std::string of the program that holds a path or a message is UTF-8. toPath() is the only way from such a text to a file.
#pragma once
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

inline std::filesystem::path toPath(const std::string& utf8Text) { return std::filesystem::path(std::u8string(utf8Text.begin(), utf8Text.end())); }
// Throws if a name is not valid Unicode.
inline std::string utf8(const std::filesystem::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

// The text with every byte that does not belong to valid UTF-8 replaced by U+FFFD. Messages of the system can have another encoding.
inline std::string validUtf8(const std::string& s) {
    std::string r;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = (unsigned char)s[i];
        const size_t n = c < 0x80 ? 1 : c >= 0xc2 && c < 0xe0 ? 2 : c >= 0xe0 && c < 0xf0 ? 3 : c >= 0xf0 && c < 0xf5 ? 4 : 0;
        bool good = n > 0 && i + n <= s.size();
        for (size_t j = 1; good && j < n; ++j) good = ((unsigned char)s[i + j] & 0xc0) == 0x80;
        if (good && n > 2) {   // no overlong form, no surrogate, nothing above U+10FFFF
            const unsigned char d = (unsigned char)s[i + 1];
            good = !(c == 0xe0 && d < 0xa0) && !(c == 0xed && d >= 0xa0) && !(c == 0xf0 && d < 0x90) && !(c == 0xf4 && d >= 0x90);
        }
        if (good) { r.append(s, i, n); i += n; }
        else { r += "\xef\xbf\xbd"; ++i; }
    }
    return r;
}

// Text of an error. The message of a file system error of the library contains the path in the encoding of the system.
inline std::string errorText(const std::exception& e) {
    const auto* f = dynamic_cast<const std::filesystem::filesystem_error*>(&e);
    if (!f) return validUtf8(e.what());
    std::string s = "file system error " + std::to_string(f->code().value()) + " (" + validUtf8(f->code().message()) + ")";
    try {
        if (!f->path1().empty()) s += ": " + utf8(f->path1());
        if (!f->path2().empty()) s += " -> " + utf8(f->path2());
    } catch (const std::exception&) {}
    return s;
}

inline FILE* openFile(const std::filesystem::path& p, const char* mode) {
#ifdef _WIN32
    return _wfopen(p.c_str(), std::wstring(mode, mode + std::char_traits<char>::length(mode)).c_str());
#else
    return std::fopen(p.c_str(), mode);
#endif
}

// Forces the content of an open file to the disk (N1-04). Without it, a loss of power after a renaming can leave an empty file.
inline bool forceToDisk(FILE* f) {
#ifdef _WIN32
    return std::fflush(f) == 0 && _commit(_fileno(f)) == 0;
#else
    return std::fflush(f) == 0 && fsync(fileno(f)) == 0;
#endif
}

// Writes a file that does not exist yet. False if the name is taken: nothing is ever replaced.
inline bool writeNew(const std::filesystem::path& p, const std::string& data) {
    FILE* f = openFile(p, "wbx");
    if (!f) {
        if (std::filesystem::exists(p)) return false;
        throw std::runtime_error("cannot write " + utf8(p));
    }
    const bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size() && forceToDisk(f);
    if (std::fclose(f) != 0 || !ok) throw std::runtime_error("short write to " + utf8(p));
    return true;
}

// The whole content. `name` is only used in the message of an error. limit: a file with more bytes is refused when the first byte beyond
// it is read, so no more than limit + 64 KiB are ever held (review of 1.0.0, S6).
inline std::string readFile(const std::filesystem::path& p, const std::string& name, unsigned long long limit = ~0ull) {
    FILE* f = openFile(p, "rb");
    if (!f) throw std::runtime_error("cannot open " + name);
    std::string s;
    char buf[65536];
    for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) {
        s.append(buf, n);
        if (s.size() > limit) { std::fclose(f); throw std::runtime_error(name + " has more than " + std::to_string(limit) + " bytes, the largest size allowed. It was not read"); }
    }
    const bool ok = !std::ferror(f);
    std::fclose(f);
    if (!ok) throw std::runtime_error("cannot read " + name);
    return s;
}
