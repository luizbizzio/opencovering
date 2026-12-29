// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Luiz Bizzio
// Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
// Safe writing of checkpoints and coverings (N1-02, N1-04), and the lock of a run folder (N1-19). The rules are in docs/CHECKPOINT_FORMAT.md,
// section 6, and in docs/RESUME_AND_STOP.md.
//
// Not part of files.hpp, because windows.h defines `near`, a name that exact.hpp uses.
#pragma once
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <system_error>
#include <thread>
#include <vector>
#include "files.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <fcntl.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#endif

inline std::filesystem::path withEnd(std::filesystem::path p, const char* end) { return p += end; }

inline constexpr double RETRY_SECONDS = 2;      // how long a step is repeated if a file is in use

inline std::filesystem::path previousName(const std::filesystem::path& p) { return withEnd(p, ".previous"); }
// Names for a content that cannot be written under the name p.
inline std::vector<std::filesystem::path> otherNames(const std::filesystem::path& p) {
    std::vector<std::filesystem::path> r{withEnd(p, ".other")};
    for (int n = 2; n < 10; ++n) r.push_back(withEnd(p, (".other_" + std::to_string(n)).c_str()));
    return r;
}

// The steps of saveFile(). Each returns "" or the reason why it failed.
namespace saving {
namespace fs = std::filesystem;
inline std::string reason(const std::string& what, const std::error_code& e) { return what + ": " + validUtf8(e.message()) + " (" + std::to_string(e.value()) + ")"; }
inline std::error_code last() { return {errno, std::generic_category()}; }

// A name that is a symbolic link is never used: behind it can be another file of the run, also a temporary one (N4-04-10). A link that is
// made later by another program is not covered. Returns "" or the reason.
inline std::string refuseLink(const fs::path& p) {
    std::error_code e;
    return fs::is_symlink(fs::symlink_status(p, e)) ? "cannot use " + utf8(p) + ": the name is a symbolic link" : "";
}
// Makes a temporary name free. The name can belong to a file that has another name too: then only the name goes, not the content (N4-04-05).
inline std::string freeName(const fs::path& p) {
    std::error_code e;
    const fs::file_status s = fs::symlink_status(p, e);
    if (!fs::exists(s) || fs::is_directory(s)) return "";      // a folder: the next step reports it
    fs::remove(p, e);
    return e ? reason("cannot remove the older file " + utf8(p), e) : "";
}
// Always a new file, never the content of an old one.
inline std::string write(const fs::path& p, const std::string& data, bool& made) {
    if (const std::string why = freeName(p); !why.empty()) return why;
    FILE* f = openFile(p, "wbx");
    if (!f) return reason("cannot write " + utf8(p), last());
    made = true;
    const bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size() && forceToDisk(f);
    const std::error_code e = last();
    if (std::fclose(f) != 0 || !ok) return reason("cannot write all of " + utf8(p), e);
    return "";
}
// One operation of the file system: the name `to` always belongs to a complete file, the old one or the new one.
inline std::string replace(const fs::path& from, const fs::path& to) {
    std::error_code e;
#ifdef _WIN32
    if (!MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) e = {(int)GetLastError(), std::system_category()};
#else
    fs::rename(from, to, e);
    if (const int d = e ? -1 : ::open(to.parent_path().empty() ? "." : to.parent_path().c_str(), O_RDONLY); d >= 0) { fsync(d); ::close(d); }
#endif
    return e ? reason("cannot rename " + utf8(from) + " to " + utf8(to), e) : "";
}
// The same for a name that must be free: an existing file is never replaced.
inline std::string publish(const fs::path& from, const fs::path& to) {
    std::error_code e;
#ifdef _WIN32
    if (!MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH)) e = {(int)GetLastError(), std::system_category()};
#else
    fs::create_hard_link(from, to, e);
    if (e && e != std::errc::file_exists) fs::copy_file(from, to, fs::copy_options::none, e);      // no second names here. It fails if `to` exists
    if (!e) { std::error_code r; fs::remove(from, r); }
    if (const int d = e ? -1 : ::open(to.parent_path().empty() ? "." : to.parent_path().c_str(), O_RDONLY); d >= 0) { fsync(d); ::close(d); }
#endif
    return e ? reason("cannot rename " + utf8(from) + " to " + utf8(to), e) : "";
}
// Opens a new file under the first free name of name(1), name(2) ... A file that exists is never opened, also not through a link.
// If there is none: null, and the reason.
template <class F> FILE* openFirstFree(F&& name, fs::path& p, std::string& why) {
    for (int n = 1; n <= 100000; ++n) {
        p = name(n);
        std::error_code e;
        auto taken = [&] { return fs::exists(fs::symlink_status(p, e)); };
        if (taken()) continue;
        if (FILE* f = openFile(p, "wbx")) return f;
        const std::error_code cause = last();
        if (taken()) continue;      // since a moment ago
        why = reason("cannot write " + utf8(p), cause);
        return nullptr;
    }
    why = "no free name like " + utf8(p);
    return nullptr;
}
inline void removeFile(const fs::path& p) { std::error_code e; if (fs::is_regular_file(p, e)) fs::remove(p, e); }
// A second name for the same file, or a copy where the file system has no second names.
inline std::string secondName(const fs::path& p, const fs::path& second) {
    if (const std::string why = freeName(second); !why.empty()) return why;
    std::error_code e;
    fs::create_hard_link(p, second, e);
    if (!e) return "";
    fs::copy_file(p, second, fs::copy_options::none, e);      // it fails if the name exists
    if (e) return reason("cannot copy " + utf8(p) + " to " + utf8(second), e);
    FILE* f = openFile(second, "rb+");
    const bool ok = f && forceToDisk(f);
    if (f) std::fclose(f);
    return ok ? "" : "cannot write " + utf8(second);
}
// Repeats a step until it succeeds. The time is counted from the first failure of all steps with the same Patience.
struct Patience {
    double seconds;
    std::chrono::steady_clock::time_point begin{};
    bool failed = false;
    template <class F> std::string operator()(F&& step) {
        for (int ms = 1;; ms = std::min(2 * ms, 100)) {
            const std::string why = step();
            const auto now = std::chrono::steady_clock::now();
            if (why.empty()) return why;
            if (!failed) { failed = true; begin = now; }
            if (std::chrono::duration<double>(now - begin).count() >= seconds) return why;
            std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        }
    }
};
}  // namespace saving

// done: the content is complete under the name p. problem: why not, or, if done, why the previous copy was not renewed.
struct Saved { bool done; std::string problem; };

// Writes `data` under the name p. An existing file is replaced in one operation, after the new one is complete on the disk.
// previous: the replaced file stays as previousName(p). If one of the two names is a symbolic link, nothing is changed.
inline Saved saveFile(const std::filesystem::path& p, const std::string& data, bool previous, double seconds) {
    const std::filesystem::path tmp = withEnd(p, ".tmp"), second = withEnd(previousName(p), ".tmp");
    for (const auto& x : {p, previousName(p)}) if (const std::string link = saving::refuseLink(x); !link.empty() && (previous || x == p)) return {false, link};
    saving::Patience repeat{seconds};
    bool made = false, kept = false;
    std::error_code e;
    std::string why = repeat([&] { return saving::write(tmp, data, made); });
    if (why.empty() && previous && std::filesystem::exists(p, e)) {
        why = repeat([&] { return saving::secondName(p, second); });
        kept = why.empty();
    }
    if (why.empty()) why = repeat([&] { return saving::replace(tmp, p); });
    if (!why.empty()) {      // the file under the name p was not touched
        if (made) saving::removeFile(tmp);
        saving::removeFile(second);
        return {false, why};
    }
    if (kept) {
        why = repeat([&] { return saving::replace(second, previousName(p)); });
        if (!why.empty()) saving::removeFile(second);
    }
    return {true, why};
}

// Writes `data` under the name p only if the name is free (N4-04-04). Returns "" or the reason why the name cannot be used.
// other: the name belongs to a file with another content. It was not touched. A symbolic link is not touched and not followed.
inline std::string saveNew(const std::filesystem::path& p, const std::string& data, double seconds, bool& other) {
    const std::filesystem::path tmp = withEnd(p, ".tmp");
    bool made = false;
    other = false;
    if (const std::string link = saving::refuseLink(p); !link.empty()) return link;
    const std::string why = saving::Patience{seconds}([&]() -> std::string {
        std::error_code e;
        if (!std::filesystem::exists(std::filesystem::symlink_status(p, e))) {
            std::string x = saving::write(tmp, data, made);
            if (x.empty()) x = saving::publish(tmp, p);      // fails if the name is taken now: then the new file is examined
            if (!x.empty()) return x;
            made = false;
        }
        try { other = readFile(p, utf8(p)) != data; return ""; }      // a new file too
        catch (const std::exception& x) { return errorText(x); }
    });
    if (made) saving::removeFile(tmp);
    return why;
}

// ---- files that are only appended to: log.jsonl and history.tsv ---------------------------------

// An open file for appending, and what it held when it was opened.
struct Appended { FILE* f = nullptr; unsigned long long size = 0; bool endsLine = true; };

// Opens p for appending, or creates it. Only a regular file with one name is used (review of 1.0.0, B1): a second name (a hard link)
// can belong to a covering or to any file outside the folder, and every line would be appended to it. The open file itself is examined,
// not the name. On Linux a symbolic link is not followed; on Windows the folder was examined for links before. endsLine: the file is empty or its last byte is an end of line.
// Returns f == nullptr and the reason if the file cannot be used; nothing was written then.
inline Appended openAppend(const std::filesystem::path& p, std::string& why) {
    Appended a;
#ifdef _WIN32
    HANDLE h = CreateFileW(p.c_str(), FILE_APPEND_DATA | FILE_READ_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);      // a symbolic link was refused before (refuseLinksAndOldFiles); other reparse points are normal files
    if (h == INVALID_HANDLE_VALUE) { why = saving::reason("cannot open " + utf8(p), {(int)GetLastError(), std::system_category()}); return a; }
    BY_HANDLE_FILE_INFORMATION i{};
    if (!GetFileInformationByHandle(h, &i) || GetFileType(h) != FILE_TYPE_DISK) {
        why = saving::reason("cannot examine " + utf8(p), {(int)GetLastError(), std::system_category()});
        CloseHandle(h);
        return a;
    }
    const bool regular = !(i.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
    const unsigned long links = i.nNumberOfLinks;
    a.size = (unsigned long long)i.nFileSizeHigh << 32 | i.nFileSizeLow;
    if (regular && links == 1 && a.size > 0) {
        LARGE_INTEGER at; at.QuadPart = (LONGLONG)a.size - 1;
        char end = 0; DWORD n = 0;
        if (SetFilePointerEx(h, at, nullptr, FILE_BEGIN) && ReadFile(h, &end, 1, &n, nullptr) && n == 1) a.endsLine = end == '\n';
    }
    const int fd = regular && links == 1 ? _open_osfhandle((intptr_t)h, _O_APPEND | _O_BINARY) : -1;
    if (fd < 0) CloseHandle(h);
    else if (!(a.f = _fdopen(fd, "ab"))) _close(fd);
#else
    const int fd = ::open(p.c_str(), O_RDWR | O_APPEND | O_CREAT | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC, 0666);      // O_NONBLOCK: a pipe does not wait
    if (fd < 0) { why = saving::reason("cannot open " + utf8(p), saving::last()); return a; }
    struct stat s{};
    if (fstat(fd, &s) != 0) { why = saving::reason("cannot examine " + utf8(p), saving::last()); ::close(fd); return a; }
    const bool regular = S_ISREG(s.st_mode);
    const unsigned long links = (unsigned long)s.st_nlink;
    a.size = (unsigned long long)s.st_size;
    if (regular && links == 1 && a.size > 0) { char end = 0; a.endsLine = pread(fd, &end, 1, (off_t)a.size - 1) == 1 && end == '\n'; }
    if (regular && links == 1) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK); a.f = fdopen(fd, "ab"); }
    if (!a.f) ::close(fd);
#endif
    if (a.f) return a;
    if (!regular) why = utf8(p) + " is not a regular file";
    else if (links != 1) why = utf8(p) + " has " + std::to_string(links) + " names (hard links). Each line would also be added to the file under the other names, which may be a covering";
    else why = "cannot open " + utf8(p);
    return a;
}

// ---- one run for each folder (N1-19) -------------------------------------------------------------

// The system holds the lock, not the file run.lock: it is released when the process ends, also after a crash. The file stays
// and is empty. That it exists means nothing.
class FolderLock {
public:
    explicit FolderLock(const std::filesystem::path& folder) {
        const std::filesystem::path p = folder / "run.lock";
        const std::string busy = "another run is using the folder " + utf8(folder);
#ifdef _WIN32
        const std::string why = saving::Patience{RETRY_SECONDS}([&]() -> std::string {      // others may read or write the file, but not remove it
            h = CreateFileW(p.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            return h != INVALID_HANDLE_VALUE ? "" : saving::reason("cannot open " + utf8(p), {(int)GetLastError(), std::system_category()});
        });
        if (!why.empty()) throw std::runtime_error(why);
        OVERLAPPED place{};
        place.OffsetHigh = 0x40000000;      // a byte far behind the end: a locked byte cannot be read, and a backup must be able to read the file
        if (LockFileEx(h, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &place)) return;
        const DWORD e = GetLastError();
        CloseHandle(h);
        throw std::runtime_error(e == ERROR_LOCK_VIOLATION || e == ERROR_IO_PENDING ? busy : saving::reason("cannot lock " + utf8(p), {(int)e, std::system_category()}));
#else
        h = ::open(p.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0666);
        if (h < 0) throw std::runtime_error(saving::reason("cannot open " + utf8(p), saving::last()));
        if (flock(h, LOCK_EX | LOCK_NB) == 0) return;
        const std::error_code e = saving::last();
        ::close(h);
        throw std::runtime_error(e.value() == EWOULDBLOCK ? busy : saving::reason("cannot lock " + utf8(p), e));
#endif
    }
#ifdef _WIN32
    ~FolderLock() { CloseHandle(h); }
#else
    ~FolderLock() { ::close(h); }
#endif
    FolderLock(const FolderLock&) = delete;
    FolderLock& operator=(const FolderLock&) = delete;
private:
#ifdef _WIN32
    HANDLE h = INVALID_HANDLE_VALUE;
#else
    int h = -1;
#endif
};
