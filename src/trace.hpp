// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Luiz Bizzio
// Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
// The trace files of a session (--trace). They are made and checked before any worker makes a move (ASTRA-N1-02).
// Rules: section 1 of docs/RESUME_AND_STOP.md.
#pragma once
#include <utility>
#include "saving.hpp"
#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#endif

struct TraceFile { FILE* f = nullptr; std::filesystem::path name; };

namespace tracing {
inline constexpr char HEAD[] = "step,size,unc,unc_wmax,unc_wmean,all_wmean,moves,mean_gain,mean_cover_weight,mean_loss,share_nonpositive,halvings\n";

// Closes a file that this process has just made and removes it. The file under the name is opened again and removed only if it is the same
// file, by the number that the system gives it, and holds exactly the first `bytes` bytes of HEAD (N4-06-01). In doubt it stays. Returns "" or
// the reason. Windows: the file is read and removed through one handle, and no other program can have it open meanwhile. Elsewhere another
// program could act between the test and the removal, or have the file open.
inline std::string takeBack(TraceFile& t, unsigned long long bytes) {
    if (!t.f) return "";
    FILE* f = t.f;
    t.f = nullptr;
    const std::string wanted(HEAD, (size_t)std::min<unsigned long long>(bytes, sizeof HEAD - 1));
    std::string found(wanted.size() + 1, '\0');      // one byte more, so that a longer file is noticed
    size_t got = 0;
    const std::string stays = utf8(t.name) + " was made by this start and stays: ";
#ifdef _WIN32
    BY_HANDLE_FILE_INFORMATION made{}, now{};
    const bool known = GetFileInformationByHandle((HANDLE)_get_osfhandle(_fileno(f)), &made) != 0;
    std::fclose(f);
    if (!known) return stays + "it cannot be identified";
    HANDLE h = INVALID_HANDLE_VALUE;
    std::string why = saving::Patience{RETRY_SECONDS}([&]() -> std::string {      // no other program may have it open
        h = CreateFileW(t.name.c_str(), GENERIC_READ | DELETE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        return h != INVALID_HANDLE_VALUE ? "" : saving::reason(stays + "it cannot be opened", {(int)GetLastError(), std::system_category()});
    });
    if (!why.empty()) return why;
    auto readAll = [&] {
        for (DWORD n = 1; n && got < found.size(); got += n) if (!ReadFile(h, &found[got], (DWORD)(found.size() - got), &n, nullptr)) return false;
        return true;
    };
    if (!GetFileInformationByHandle(h, &now)) why = "it cannot be identified";
    else if (now.dwVolumeSerialNumber != made.dwVolumeSerialNumber || now.nFileIndexHigh != made.nFileIndexHigh || now.nFileIndexLow != made.nFileIndexLow) why = "another file has its name now";
    else if (!readAll()) why = "it cannot be read";
    else if (wanted.size() != bytes || got != bytes || found.compare(0, got, wanted) != 0) why = "another program has changed it";
    else {
        FILE_DISPOSITION_INFO remove{TRUE};
        if (!SetFileInformationByHandle(h, FileDispositionInfo, &remove, sizeof remove)) why = "it cannot be removed";
    }
    CloseHandle(h);
#else
    struct stat made{}, now{};
    const bool known = fstat(fileno(f), &made) == 0;
    std::fclose(f);
    std::string why;
    const int h = ::open(t.name.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    auto readAll = [&] {
        while (got < found.size()) {
            const ssize_t n = ::read(h, &found[got], found.size() - got);
            if (n < 0) return false;
            if (n == 0) break;
            got += (size_t)n;
        }
        return true;
    };
    if (!known || h < 0 || fstat(h, &now) != 0) why = "it cannot be identified";
    else if (now.st_dev != made.st_dev || now.st_ino != made.st_ino) why = "another file has its name now";
    else if (!readAll()) why = "it cannot be read";
    else if (wanted.size() != bytes || got != bytes || found.compare(0, got, wanted) != 0) why = "another program has changed it";
    else if (::unlink(t.name.c_str()) != 0) why = "it cannot be removed";
    if (h >= 0) ::close(h);
#endif
    return why.empty() ? "" : stays + why;
}
}  // namespace tracing

// The files of all workers. Until give() they belong to this object: if the start fails, undo() removes them and names those that stay.
class Traces {
public:
    Traces(std::filesystem::path folder_, int workers) : folder(std::move(folder_)), files((size_t)workers) {}
    ~Traces() { try { undo(); } catch (...) {} }      // only if undo() was not called: then nobody is left to name a file
    Traces(const Traces&) = delete;
    Traces& operator=(const Traces&) = delete;

    // trace_<worker>.csv, after a resume trace_<worker>_s<session>.csv, always a new file. If the name is taken: _2, _3 and so on before the
    // end. The first line is written and handed to the system. Throws if this fails, and removes the files made so far.
    void make(int worker, unsigned session) {
        TraceFile& t = files[(size_t)worker];
        const std::string base = "trace_" + std::to_string(worker) + (session > 1 ? "_s" + std::to_string(session) : "");
        std::string why;
        t.f = saving::openFirstFree([&](int n) { return folder / (base + (n > 1 ? "_" + std::to_string(n) : "") + ".csv"); }, t.name, why);
        if (t.f && (std::fputs(tracing::HEAD, t.f) < 0 || std::fflush(t.f) != 0)) why = saving::reason("cannot write all of " + utf8(t.name), saving::last());
        if (why.empty()) return;
        const std::string left = undo();
        throw std::runtime_error("--trace: the trace file of worker " + std::to_string(worker) + " cannot be made: " + why + ". No worker has made a move" + (left.empty() ? "" : ". " + left));
    }
    // From now on the file belongs to the worker and stays.
    TraceFile give(int worker) { return std::exchange(files[(size_t)worker], TraceFile{}); }
    // Removes the files that no worker has. Returns "" or the files that stay, with the reasons. A second call finds nothing.
    std::string undo() {
        std::string left;
        for (TraceFile& t : files) if (const std::string why = tracing::takeBack(t, sizeof tracing::HEAD - 1); !why.empty()) left += (left.empty() ? "" : ". ") + why;
        return left;
    }

private:
    std::filesystem::path folder;
    std::vector<TraceFile> files;
};
