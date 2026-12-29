// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Luiz Bizzio
// Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
// OpenCovering: CPU search for covering designs C(v,k,t), t = 2 or 3. Called covsearch up to version 0.1.0.
// Search scheme after wls2 by W. van Staden (MIT; github.com/WynandVStaden/covering-design-records); independent implementation.
// Subcommands: search, profile, selftest, bench. `help` lists all options. The name of the program is identity::PROGRAM, and nowhere else.
//
// Marks in the comments of all sources: v3, phase 2, phase 3 and stage 3 to stage 6 are versions of the original project in which a part was
// added; H1 to H4, O1 to O7, A1 and A2 are its experiments. N1-.., ASTRA-N1-.. and N4-.. are findings of the audit and of the reviews.
#include "worker.hpp"
#include "screen.hpp"
#include "history.hpp"
#ifndef _WIN32
#include <unistd.h>
#endif
#if defined(_MSC_VER)
#include <intrin.h>
#elif defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#endif

// ------------------------------------------------------------------------------------------------

// Fields of the start event that identify program, sources, build and input files (N1-09).
static std::string identityJson(const Config& cfg) {
    std::string files;
    for (const InputFile& f : cfg.inputs)
        files += (files.empty() ? "" : ",") + ("{\"option\":" + jsonStr(f.option)) + ",\"path\":" + jsonStr(f.path) + ",\"bytes\":" + std::to_string(f.bytes) + ",\"sha256\":\"" + f.sha256 + "\"}";
    return ",\"schema_version\":" + std::to_string(identity::SCHEMA_VERSION) + ",\"program\":" + jsonStr(identity::PROGRAM) + ",\"version\":" + jsonStr(identity::VERSION) +
        ",\"build_variant\":" + jsonStr(identity::VARIANT) + ",\"commit\":" + jsonStr(COVSEARCH_COMMIT) + ",\"commit_state\":" + jsonStr(COVSEARCH_COMMIT_STATE) +
        ",\"source_tree_hash\":" + jsonStr(COVSEARCH_SOURCE_TREE_HASH) + ",\"executable_sha256\":" + jsonStr(identity::executableSha256()) +
        ",\"compiler\":" + jsonStr(COVSEARCH_COMPILER) + ",\"compiler_options\":" + jsonStr(identity::OPTIONS) + ",\"input_files\":[" + files + "]";
}

// Fields of cover, stop, progress and result events that count only the present session, not the whole run (ASTRA-N1-09).
static const std::vector<std::string> SESSION_FIELDS = {"wall", "peak_mib", "solved_at", "exact_tries", "exact_hits", "exact_filtered", "exact_aborted", "mean_uncovered", "mean_uncovered_samples",
    "mean_uncovered_per_worker", "mean_uncovered_samples_per_worker", "pair_evals_per_worker"};

// A mean without samples does not exist. It is null, never 0 (N1-32).
static std::string meanJson(u64 sum, u64 n) { return n ? std::to_string((double)sum / n) : "null"; }

// Where the program is, for the error event of runSearch().
struct Place { const char* stage = "start"; int worker = -1; bool reported = false; };

// The threads of a search. They are joined on every way out, also after an exception: then they are told to stop first (ASTRA-N1-08).
struct Threads {
    std::vector<std::thread> all;
    void join() { for (auto& t : all) if (t.joinable()) t.join(); }
    ~Threads() {
        for (auto& t : all) if (t.joinable()) { stopAll(Cause::error); break; }
        join();
    }
};

// The errors of a search, one place for each worker (N4-06-02). Only the thread of a worker writes into its place, or the main thread if there
// is no such thread or after it is joined. add() never throws: no exception may leave a thread.
struct Errors {
    std::vector<std::string> text;
    std::vector<char> nameless;                  // there was an error, but no memory for its text
    explicit Errors(int workers) : text(workers), nameless(workers, 0) {}
    void add(Shared& sh, int i, i64 step, const std::string& what) noexcept {
        stopAll(Cause::error);
        try { text[i] += (text[i].empty() ? "" : ". Also: ") + what; }
        catch (...) { nameless[i] = 1; }
        try { sh.notes.screenOnly(sh.elapsed(), "error, worker " + std::to_string(i) + ": " + what); } catch (...) {}      // only if the screen is drawn
        try { sh.error("search", i, step, what); }
        catch (...) { sh.logFailed = true; }      // the line is missing in the log
    }
    // Runs `step`. Whatever it throws becomes an error of worker i.
    template <class F> void guard(Shared& sh, int i, const u64& at, F&& step) noexcept {
        try {
            try { step(); }
            catch (const std::exception& e) { add(sh, i, (i64)at, errorText(e)); }
            catch (...) { add(sh, i, (i64)at, "unknown error"); }
        } catch (...) { nameless[i] = 1; sh.logFailed = true; stopAll(Cause::error); }      // no memory for the text of the error
    }
    // "" or all errors, in the order of the workers.
    std::string all() const {
        std::string s;
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i].empty() && !nameless[i]) continue;
            s += (s.empty() ? "" : ". ") + ("worker " + std::to_string(i)) + ": " + text[i];
            if (nameless[i]) s += std::string(text[i].empty() ? "" : ". Also: ") + "an error whose text is lost, because there was no memory for it";
        }
        return s;
    }
};

// What bench needs of the last search: moves of all workers in this session, and its time.
struct Summary { u64 steps = 0; double wall = 0; };
static Summary gSummary;

template <int T>
int searchWithLog(const Config& cfg, const Options& o, Shared& sh, Place& place, Traces& traces, const std::string& label, const std::string& note) {
    sh.board = std::make_unique<live::Board>(cfg.threads);      // before the first worker
    std::vector<std::unique_ptr<Worker<T>>> w;
    std::vector<char> resumed(cfg.threads, 0);
    std::vector<checkpoint::Stored> states(cfg.threads);
    for (int i = 0; i < cfg.threads; ++i) {
        place.worker = i;                    // all files are examined before the first state is built
        if (cfg.resume) { states[i] = Worker<T>::readState(cfg, i); resumed[i] = 1; }
        else if (Worker<T>::hasState(cfg, i)) throw std::runtime_error("run directory already has checkpoints; use --resume 1 or another --dir");
    }
    bool stored = false;                     // a stored covering is below --lowest-target
    for (int i = 0; i < cfg.threads; ++i) {
        place.worker = i;
        w.push_back(std::make_unique<Worker<T>>(cfg, sh, i));
        if (!resumed[i]) continue;
        Worker<T>::aboutState(w[i]->ckptPath(), [&] { w[i]->restore(states[i]); });
        states[i] = checkpoint::Stored();
        sh.reported(w[i]->solved);
        stored = stored || !w[i]->belowLimit().empty();
    }
    if (cfg.trace && cfg.resume && !stored)      // before any move. A new start has made them already
        for (int i = 0; i < cfg.threads; ++i) {
            place.worker = i;
            if (w[i]->canMove()) traces.make(i, w[i]->sessions);
        }
    place.worker = -1;
    std::vector<std::string> begins;
    for (auto& x : w) begins.push_back(std::to_string(x->step));
    sh.event("{\"event\":\"start\",\"utc\":\"" + utcNow() + "\",\"command\":" + jsonStr(o.line) + ",\"build\":" + jsonStr(std::string(__DATE__) + " " + __TIME__ +
#ifdef _MSC_VER
        " msvc " + std::to_string(_MSC_FULL_VER)
#else
        " " + std::string(__VERSION__)
#endif
        ) + ",\"hardware_threads\":" + std::to_string(std::thread::hardware_concurrency()) + ",\"resumed\":" + (cfg.resume ? "true" : "false") + identityJson(cfg) + optionsJson(cfg, o) + ",\"session_fields\":" + jsonList(SESSION_FIELDS, true) + ",\"step_per_worker\":" + jsonList(begins, false) + "}");
    for (auto& x : w) x->takeTrace(traces.give(x->id));
    if (stored) {                            // no worker makes a move. A state is written only if its covering was not reported yet
        for (auto& x : w) {
            place.worker = x->id;
            if (resumed[x->id] && x->openBelow()) x->reportOpenBelow();
            else if (const Cover c = x->belowLimit(); resumed[x->id] && !c.empty()) x->reportBelow(c);
            x->stopReason = "below_lowest_target";
        }
        place.worker = -1;
        sh.below = true;
    }
    else if (cfg.resume && sh.bestBlocks < 1 << 30) {      // the smallest covering has a file, or gets it again. Only one worker had one
        Worker<T>* first = nullptr;
        bool found = false;
        for (auto& x : w) if (x->solved == sh.bestBlocks && !found) { found = !x->fileOf(x->smallest()).empty(); if (!first) first = x.get(); }
        if (!found) { place.worker = first->id; first->restoreFile(); place.worker = -1; }
    }
    const int starts = stored ? 0 : cfg.threads;
    std::atomic<int> live{0};                    // threads that were made and have not ended
    Errors errors(cfg.threads);
    screen::Screen scr(cfg, sh, label, note);    // before the threads: their messages go to it. It ends after them
    double before = 0;                           // seconds of the run before this session, for history.tsv
    for (auto& x : w) before = std::max(before, x->usedSeconds);
    history::Writer hist(cfg, sh, cfg.resume ? before : 0);      // only this thread writes it
    std::vector<u64> begun(cfg.threads, 0);      // steps of each worker at the start of this session
    for (int i = 0; i < cfg.threads; ++i) begun[i] = w[i]->step;
    Threads th;                                  // after everything that a thread uses
    th.all.reserve(starts);
    for (int i = 0; i < starts; ++i) {
        const i64 begin = (i64)w[i]->step;
        ++live;
        try {
            th.all.emplace_back([&, i] {
                errors.guard(sh, i, w[i]->step, [&] { w[i]->run(resumed[i]); });
                errors.guard(sh, i, w[i]->step, [&] { w[i]->flushTrace(true); });      // still open only after an error
                --live;
            });
        } catch (const std::exception& e) {      // this worker and the later ones never run, so none of their files is written. The others save and stop
            --live;
            errors.add(sh, i, begin, "cannot start the thread of worker " + std::to_string(i) + ": " + errorText(e) + ". " +
                (i ? "The workers before it were stopped and save their states. " : "") + "This worker and the later ones made no move");
            break;
        }
    }
    double next = cfg.reportSeconds, nextFrame = 0;
    while (live > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        hist.tick(sh.elapsed());
        if (scr.active()) {                      // the screen replaces the progress lines; only this thread draws
            if (sh.elapsed() >= nextFrame) { scr.draw(); nextFrame = sh.elapsed() + 1.0; }
            continue;
        }
        if (sh.elapsed() >= next) {
            const int smallest = sh.bestBlocks;      // read once
            if (smallest == 1 << 30) std::printf("[%9.0fs] running, smallest covering so far: none\n", sh.elapsed());
            else std::printf("[%9.0fs] running, smallest covering so far: %d\n", sh.elapsed(), smallest);
            std::fflush(stdout);
            next = sh.elapsed() + cfg.reportSeconds;
        }
    }
    th.join();
    hist.tick(sh.elapsed(), true);
    scr.finish();                                // the last frame and the messages, before any error or the result line
    for (auto& x : w) errors.guard(sh, x->id, x->step, [&] { x->flushTrace(true); });      // open only if the worker never ran
    place.stage = "end";
    if (std::string error = errors.all(); !error.empty()) {
        place.reported = true;
        if (sh.withoutFile) {                    // can the run be resumed? Every worker needs its checkpoint (N4-05-03)
            std::string missing;
            for (auto& x : w) if (const std::string why = x->notReady(); !why.empty()) missing += (missing.empty() ? "" : "; ") + why;
            if (!missing.empty()) error += ". This run cannot be resumed as it is: " + missing;
        }
        throw std::runtime_error(error + (sh.elsewhere.empty() ? "" : ". Also: " + sh.misplaced()));
    }
    u64 steps = 0, acc = 0;
    double el = sh.elapsed();
    std::string per, when, sizes, aband, resc, thx, psw, pev;
    std::vector<std::string> executed, reasons, means, samples, meansRun, samplesRun, pairsRun, halvingsRun;      // Run: the whole run, not only this session
    int minSize = 1 << 30;
    u64 uncSum = 0, uncN = 0, uncSumRun = 0, uncNRun = 0;
    for (auto& x : w) {
        const u64 sum = x->uncSum - x->loaded.uncSum, n = x->uncN - x->loaded.uncN, pairs = x->pairEvals - x->loaded.pairEvals, all = pairs + x->uncEvals - x->loaded.uncEvals;
        steps += x->step; acc += x->accepted;
        executed.push_back(std::to_string(x->step));
        reasons.push_back(x->stopReason);
        per += (per.empty() ? "" : ",") + std::to_string(x->overall);
        char b2[32];
        std::snprintf(b2, sizeof b2, "%s%.2f", when.empty() ? "" : ",", x->solvedAt);
        when += b2;
        uncSum += sum; uncN += n;
        means.push_back(meanJson(sum, n));
        samples.push_back(std::to_string(n));
        uncSumRun += x->uncSum; uncNRun += x->uncN;
        meansRun.push_back(meanJson(x->uncSum, x->uncN));
        samplesRun.push_back(std::to_string(x->uncN));
        pairsRun.push_back(std::to_string(x->pairEvals) + "/" + std::to_string(x->pairEvals + x->uncEvals));
        halvingsRun.push_back(std::to_string(x->st.halvings));
        minSize = std::min(minSize, x->overallSize);
        sizes += (sizes.empty() ? "" : ",") + std::to_string(x->overallSize);
        aband += (aband.empty() ? "" : ",") + std::to_string(x->abandons);
        resc += (resc.empty() ? "" : ",") + std::to_string(x->rescales);
        char hb[24]; std::snprintf(hb, sizeof hb, "\"%016llx\"", (unsigned long long)x->st.th);   // stage 6
        thx += (thx.empty() ? "" : ",") + std::string(hb);
        psw += (psw.empty() ? "" : ",") + std::to_string(x->phaseSwitchStep);
        pev += (pev.empty() ? "" : ",") + std::to_string(pairs) + "/" + std::to_string(all);
    }
    // The common reason. A worker that was stopped because another one reached the target does not count beside it.
    std::string reason;
    for (const std::string& r : reasons) {
        if (r == "other_worker") continue;
        if (reason.empty()) reason = r;
        else if (reason != r) reason = "mixed";
    }
    if (reason.empty()) reason = "other_worker";
    if (sh.below) reason = "below_lowest_target";      // also if a worker had ended before for another reason
    const int smallest = sh.bestBlocks, covered = smallest == 1 << 30 ? 0 : smallest;
    char buf[400];
    std::snprintf(buf, sizeof buf, "\"smallest_cover\":%d,\"target\":%d,\"wall\":%.3f,\"steps\":%llu,\"accepted\":%llu,\"peak_mib\":%.1f",
        covered, cfg.target, el, (unsigned long long)steps, (unsigned long long)acc, peakMiB());
    std::string res = "{\"event\":\"result\",\"utc\":\"" + utcNow() + "\"," + buf + ",\"open_size\":" + std::to_string(minSize) + ",\"size_per_worker\":[" + sizes + "],\"best_uncovered_per_worker\":[" + per + "],\"solved_at\":[" + when + "],\"mean_uncovered\":" + meanJson(uncSum, uncN) +
        ",\"mean_uncovered_rule\":\"" + (cfg.algo == "sa" ? "before_each_1024_proposals" : "before_each_move") + "\",\"mean_uncovered_samples\":" + std::to_string(uncN) +
        ",\"mean_uncovered_status\":\"" + (!uncN ? "no_samples" : std::count(resumed.begin(), resumed.end(), (char)1) ? "session_only" : "ok") + "\",\"mean_uncovered_per_worker\":" + jsonList(means, false) +
        ",\"mean_uncovered_samples_per_worker\":" + jsonList(samples, false) +
        ",\"mean_uncovered_run\":" + meanJson(uncSumRun, uncNRun) + ",\"mean_uncovered_samples_run\":" + std::to_string(uncNRun) + ",\"mean_uncovered_per_worker_run\":" + jsonList(meansRun, false) +
        ",\"mean_uncovered_samples_per_worker_run\":" + jsonList(samplesRun, false) + ",\"pair_evals_per_worker_run\":" + jsonList(pairsRun, true) + ",\"halvings_per_worker_run\":" + jsonList(halvingsRun, false) +
        ",\"abandons_per_worker\":[" + aband + "],\"rescales_per_worker\":[" + resc + "]" +
        ",\"requested_steps\":" + (cfg.maxSteps ? std::to_string(cfg.maxSteps) : "null") + ",\"executed_steps_per_worker\":" + jsonList(executed, false) +
        ",\"stop_reason\":" + jsonStr(reason) + ",\"stop_reason_per_worker\":" + jsonList(reasons, true) + ",\"build_variant\":" + jsonStr(identity::VARIANT) + ",\"traj_hash_per_worker\":[" + thx + "],\"phase_switch_step_per_worker\":[" + psw + "],\"pair_evals_per_worker\":[" + [&] { std::string q; size_t a = 0; while (a < pev.size()) { size_t b = pev.find(',', a); if (b == std::string::npos) b = pev.size(); q += (q.empty() ? "" : ",") + std::string("\"") + pev.substr(a, b - a) + "\""; a = b + 1; } return q; }() + "]}";
    gSummary.steps = 0;
    for (auto& x : w) gSummary.steps += x->step - begun[x->id];
    gSummary.wall = el;
    sh.event(res);
    if (scr.shownOnTerminal()) std::printf("%s", scr.summary(reason, el, gSummary.steps).c_str());      // the JSON line is in log.jsonl
    else std::printf("%s\n", res.c_str());
    if (!sh.below && covered && covered <= cfg.target && screen::stdoutIsTerminal()) {      // for a person: the file, how to check it, what next
        fs::path file;
        double at = -1;
        for (auto& x : w) if (x->solved == covered) {
            if (file.empty()) file = x->fileOf(x->smallest());
            if (x->solvedAt >= 0 && (at < 0 || x->solvedAt < at)) at = x->solvedAt;
        }
        std::printf("%s", screen::targetBlock(cfg, covered, file, at, scr.colourOn()).c_str());
    }
    if (const std::string s = sh.misplaced(); !s.empty()) { std::fflush(stdout); throw std::runtime_error(s); }      // never a silent success (N1-02)
    if (sh.below) return 4;
    return covered && covered <= cfg.target ? 0 : 3;
}

template <int T>
int runSearch(const Config& cfg, const Options& o, const std::string& label = "search", const std::string& note = "") {
    checkpoint::refuseLinksAndOldFiles(toPath(cfg.dir));      // before anything is written; also refuses a --dir that is a file
    if (cfg.resume && !fs::is_directory(toPath(cfg.dir))) throw std::runtime_error("--resume 1: the folder " + cfg.dir + " does not exist");
    if (!cfg.resume) checkpoint::refuseOldLog(toPath(cfg.dir));
    fs::create_directories(toPath(cfg.dir));
    const FolderLock lock(toPath(cfg.dir));      // before any file is opened. A second run changes nothing, not even the log
    if (!cfg.resume) checkpoint::refuseOldLog(toPath(cfg.dir));      // again: another run can have begun and ended since the first look
    Traces traces(toPath(cfg.dir), cfg.threads);
    auto withTraces = [&](const std::string& why) {      // the text of an error, and the trace files of this start that stay
        const std::string left = traces.undo();
        return why + (left.empty() ? "" : ". Also: " + left);
    };
    if (cfg.trace && !cfg.resume) {              // before the log: a refusal leaves a folder that can be used again
        bool states = false;                     // then searchWithLog() refuses
        for (int i = 0; i < cfg.threads; ++i) states = states || Worker<T>::hasState(cfg, i);
        for (int i = 0; i < cfg.threads && !states; ++i) traces.make(i, 1);
    }
    Shared sh;
    sh.begin = Clock::now();
    std::string unsafe;      // only a regular file with one name (review of 1.0.0, B1)
    const Appended log = openAppend(toPath(cfg.dir) / "log.jsonl", unsafe);
    if (!log.f) throw std::runtime_error(withTraces("cannot open the log: " + unsafe + ". Nothing was written to it"));
    sh.log = log.f;
    if (!log.endsLine && std::fputs("\n", sh.log) < 0) sh.logFailed = true;      // a line cut off by a crash stays as it is, and the next event begins a line of its own (S3)
    Place place;
    int code = 1;
    bool failed = true;
    std::string why;
    try { code = searchWithLog<T>(cfg, o, sh, place, traces, label, note); failed = false; }
    catch (const std::exception& e) { why = errorText(e); }
    catch (...) {}
    if (failed) {
        why = withTraces(why.empty() ? "unknown error" : why);
        if (!place.reported) sh.error(place.stage, place.worker, -1, why);
    }
    if (std::fclose(sh.log) != 0 || sh.logFailed) why += (why.empty() ? "" : ". Also: ") + std::string("cannot write to the log, so it is not complete");      // on every way out (N4-06-02)
    if (!why.empty()) throw std::runtime_error(why);
    return code;
}

// Every covering of profile gets a file of its own, named by the pair that gave it (N1-34). Nothing is replaced.
static fs::path keepProfileCovering(const std::string& out, const Cover& c, int v, int k, int t, int x, int A) {
    const std::string pair = std::to_string(x) + "_" + std::to_string(A);
    const std::string name = !out.empty() ? out + ".cover_" + pair
        : "cover_" + std::to_string(v) + "_" + std::to_string(k) + "_" + std::to_string(t) + "_" + std::to_string(c.size()) + "_pair_" + pair;
    for (int n = 1; n <= 100000; ++n) {
        const fs::path p = toPath(name + (n > 1 ? "_" + std::to_string(n) : "") + ".txt");
        if (writeNew(p, coverText(c))) return p;
    }
    throw std::runtime_error("no free name for " + name);
}

// Every (deleted point, dropped block) pair of a parent covering on v+1 points.
template <int T>
int runProfile(const Cover& parent, int pv, int k, const std::string& out, int top, u64 nodes, u64 seed, int lowest) {
    if ((int)parent.size() - 1 < lowest)   // N1-33
        throw std::runtime_error("profile tries to reach " + std::to_string((int)parent.size() - 1) + " blocks, below --lowest-target " + std::to_string(lowest));
    if (!out.empty() && fs::exists(toPath(out))) throw std::runtime_error("--out " + out + ": the file exists, and profile replaces nothing");
    State<T> P(pv, k, (int)parent.size());
    P.load(parent);
    if (!P.unc.empty()) throw std::runtime_error("the parent is not a covering");
    Rng rng(seed);
    struct Row { int x, A, deg, holes, cap, greedy; int exact = -1; bool opt = false; u64 nodes = 0; };
    std::vector<Row> rows;
    auto t0 = Clock::now();
    int minAlt = 1 << 30;
    for (int x = 0; x < pv; ++x) for (int A = 0; A < P.b; ++A) if (!P.mask[A].has(x)) {
        Deletion<T> d(P, x, A);
        FillProblem fp(d.coreMask, d.holes);
        for (auto& o : fp.byHole) minAlt = std::min(minAlt, (int)o.size());
        rows.push_back({x + 1, A + 1, (int)d.core.size(), fp.holes, fp.capacity(), fp.greedy(rng).misses});
    }
    double profile = std::chrono::duration<double>(Clock::now() - t0).count();
    if (minAlt < T) throw std::runtime_error("internal error: a hole has fewer than t eligible cores");
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        return std::tuple(std::max(0, a.holes - a.cap), a.greedy, a.x, a.A) < std::tuple(std::max(0, b.holes - b.cap), b.greedy, b.x, b.A);
    });
    t0 = Clock::now();
    int bestMiss = 1 << 30, solvedOpt = 0, solved = 0;      // solved: calls of the exact fill that ended (review of 1.0.0, S7)
    bool below = false;
    for (int i = 0; i < (int)rows.size() && i < top && !gStop && !below; ++i) {
        Row& r = rows[i];
        Deletion<T> d(P, r.x - 1, r.A - 1);
        FillProblem fp(d.coreMask, d.holes);
        Fill f = fp.exact(fp.greedy(rng), nodes);
        r.exact = f.misses; r.opt = f.optimal; r.nodes = f.nodes;
        ++solved;
        solvedOpt += f.optimal;
        Cover c = applyDeletion(P, r.x - 1, r.A - 1, d, f, rng);
        i64 actual = naiveUncovered(c, pv - 1, k, T);
        if (actual > f.misses) throw std::runtime_error("internal error: fill leaves more holes than predicted");
        bestMiss = std::min(bestMiss, f.misses);
        if (actual == 0) {
            const fs::path p = keepProfileCovering(out, c, pv - 1, k, T, r.x, r.A);
            if ((int)c.size() < lowest) {   // N1-31: equal blocks were merged. Written and checked, then reported, then the end
                below = true;
                std::printf("{\"event\":\"below_lowest_target\",\"utc\":\"%s\"%s}\n", utcNow().c_str(), checkedBelow(p, c.size(), pv - 1, k, T, lowest).c_str());
            }
        }
    }
    double solve = std::chrono::duration<double>(Clock::now() - t0).count();
    if (!out.empty()) {
        std::string s = "deleted_point,dropped_row,degree,holes,capacity,greedy_misses,exact_misses,proven,nodes\n";
        for (auto& r : rows) {
            s += std::to_string(r.x) + "," + std::to_string(r.A) + "," + std::to_string(r.deg) + "," + std::to_string(r.holes) + "," + std::to_string(r.cap) + "," + std::to_string(r.greedy) + ",";
            s += (r.exact < 0 ? "," : std::to_string(r.exact) + "," + (r.opt ? "1" : "0")) + "," + std::to_string(r.nodes) + "\n";
        }
        if (!writeNew(toPath(out), s)) throw std::runtime_error("--out " + out + ": the file exists, and profile replaces nothing");
    }
    int ruled = 0, bestGreedy = 1 << 30;
    for (auto& r : rows) { ruled += r.cap < r.holes; bestGreedy = std::min(bestGreedy, r.greedy); }
    const auto orNull = [](int x) { return x == 1 << 30 ? std::string("null") : std::to_string(x); };      // null: no value, never the internal 2^30
    std::printf("{\"pairs\":%zu,\"ruled_out_by_capacity\":%d,\"best_greedy_misses\":%s,\"solved\":%d,\"proven\":%d,\"best_exact_misses\":%s,\"min_alternatives\":%s,\"profile_seconds\":%.3f,\"solve_seconds\":%.3f}\n",
        rows.size(), ruled, orNull(bestGreedy).c_str(), solved, solvedOpt, orNull(bestMiss).c_str(), orNull(minAlt).c_str(), profile, solve);
    return below ? 4 : 0;
}

// The self-test works with a rule of its own since phase 2: no cap, weights raised after every move, no restart by a stall.
// Its checkpoints are compared with stored ones, so these values do not follow the defaults of the command line (N1-25).
static Config selftestConfig() {
    Config c;
    c.wcap = 1 << 20; c.localMin = false; c.stall = 0;
    return c;
}

// Randomised consistency tests of the incremental state and of the exact fill.
template <int T>
void selftestState(int v, int k, int b, u64 seed, int moves) {
    Config cfg = selftestConfig();
    cfg.v = v; cfg.k = k; cfg.t = T; cfg.start = b; cfg.target = 1; cfg.init = "random"; cfg.seed = seed; cfg.wcap = 40;
    Shared sh;
    Worker<T> w(cfg, sh, 0);
    w.freshStart();
    State<T>& s = w.st;
    s.audit();
    Rng rng(seed);
    for (int i = 0; i < moves; ++i) {
        int c = (int)rng.below(10);
        if (c < 6) {  // random swap: predicted change of the weighted cost against the real one
            int blk = (int)rng.below(s.b), o = s.row(blk)[rng.below(k)], y = (int)rng.below(v);
            if (s.mask[blk].has(y)) continue;
            auto cost = [&] { i64 z = 0; for (u32 r : s.unc) z += s.cell[r].w; return z; };
            i64 before = cost(), gain = 0;
            Mask m = s.mask[blk];
            m.clear(o); m.set(y);
            for (u32 r : s.unc) { const u8* x = &s.tp[(size_t)r * 4]; bool in = true; for (int j = 0; j < T; ++j) in = in && m.has(x[j]); if (in) gain += s.cell[r].w; }
            i64 predicted = before + s.lossRow(blk)[o] - gain;
            s.swapPoint(blk, o, y);
            if (cost() != predicted) throw std::runtime_error("selftest: wrong move delta");
            if (rng.below(2)) {  // and back again
                s.swapPoint(blk, y, o);
                if (cost() != before) throw std::runtime_error("selftest: inverse move");
            }
        } else if (c < 9) {
            if (!s.unc.empty()) { ++w.step; w.wlsMove(); }
        } else if (s.b > 2 && rng.below(2)) w.removeBlock((int)rng.below(s.b));
        else w.addRandomTo(std::min(s.b + 1, s.cap));
        s.audit();
    }
    w.step = 0;
    if (!s.unc.empty()) w.saBatch(2000);
    s.audit();
}

// stage 5: runs with the new rules, auditing the state after every move (the audit recomputes loss and the heavy list).
static void selftestStage5(u64 seed, const fs::path& folder) {
    const char* rules[] = {"f0.01", "g0.2", "nw", "c4", "u0", "f0"};
    const std::string dir = utf8(folder / (std::string(identity::SELFTEST_PREFIX) + "_stage5_selftest"));
    fs::create_directories(toPath(dir));
    for (const char* r : rules) for (int lv = 0; lv < 2; ++lv) {
        Config cfg = selftestConfig();
        cfg.v = 17; cfg.k = 6; cfg.t = 3; cfg.target = 30; cfg.init = "random"; cfg.start = 42; cfg.seed = seed; cfg.dir = dir;
        cfg.portfolio = {r}; cfg.abandon = lv ? 0 : 900; cfg.abandonGrow = lv ? 3 : 0; cfg.levelWls2 = lv; cfg.audit = 1; cfg.maxSteps = 6000; cfg.stall = 700;
        Shared sh;
        Worker<3> w(cfg, sh, 0);
        w.run(false);   // saves a checkpoint at the end
        w.st.audit();
        Worker<3> w2(cfg, sh, 0);
        if (!w2.load() || w2.delta != w.delta || w2.rescales != w.rescales || w2.abandons != w.abandons || w2.attemptStart != w.attemptStart || w2.uRef != w.uRef || w2.step != w.step)
            throw std::runtime_error("selftest: stage-5 checkpoint round trip");
        if (std::string(r)[0] == 'g' && w.rescales == 0) throw std::runtime_error("selftest: forgetting never rescaled");
    }
}

// stage 6: (a) --gain-eval uncov / pairs / auto give the same trajectory hash; (b) a run cut in two by a checkpoint
// (with --tie-age and the two-phase rule on) has the same hash as the uninterrupted run. With some seeds (b) has a new start, so its moves are
// not those of the original engine (N1-13).
static void selftestStage6(u64 seed, const fs::path& folder) {
    const std::string dir = utf8(folder / (std::string(identity::SELFTEST_PREFIX) + "_stage6_selftest"));
    fs::create_directories(toPath(dir));
    auto base = [&] { Config c = selftestConfig(); c.v = 17; c.k = 6; c.t = 3; c.target = 30; c.init = "random"; c.start = 42; c.seed = seed; c.dir = dir;
                      c.audit = 1; c.maxSteps = 6000; c.stall = 700; return c; };
    u64 h0 = 0;
    for (int g = 0; g < 3; ++g) {
#if !(defined(OPT_EVAL) && defined(OPT_ULIST))
        if (g) break;
#endif
        Config c = base(); c.gainEval = g; Shared sh; Worker<3> w(c, sh, 0); w.run(false);
        if (g == 0) h0 = w.st.th; else if (w.st.th != h0) throw std::runtime_error("selftest: --gain-eval changed the trajectory");
    }
    Config c = base(); c.tieAge = true; c.nwUntilUnc = 3; c.nwUntilStall = 2500;
    u64 full; { Shared sh; Worker<3> w(c, sh, 0); w.run(false); full = w.st.th; }
    Config c1 = c; c1.maxSteps = 2999;
    { Shared sh; Worker<3> w(c1, sh, 0); w.run(false); }
    { Shared sh; Worker<3> w(c, sh, 0); if (!w.load()) throw std::runtime_error("selftest: no stage-6 checkpoint"); w.run(true);
      if (w.st.th != full) throw std::runtime_error("selftest: resumed run differs from the uninterrupted one"); }
}

static void selftestFill(u64 seed) {  // exact fill against exhaustive enumeration
    Rng rng(seed);
    int v = 8, nc = 1 + (int)rng.below(5), size = 3 + (int)rng.below(2);
    std::vector<Mask> cores;
    for (int i = 0; i < nc; ++i) { Mask m; for (int n = 0; n < size;) { int p = (int)rng.below(v); if (!m.has(p)) { m.set(p); ++n; } } cores.push_back(m); }
    std::vector<std::vector<u8>> H;
    for (int a = 0; a < v; ++a) for (int b = a + 1; b < v; ++b) for (int c = b + 1; c < v; ++c) {
        bool in = false;
        for (auto& m : cores) in = in || (m.has(a) && m.has(b) && m.has(c));
        if (!in && rng.below(4) == 0) H.push_back({(u8)a, (u8)b, (u8)c});
    }
    if (H.empty()) return;
    FillProblem fp(cores, H);
    Fill g = fp.greedy(rng), e = fp.exact(g, ~0ull);
    int best = 1 << 30;
    std::vector<int> y(nc, 0);
    for (;;) {
        int miss = 0;
        for (auto& h : H) {
            bool ok = false;
            for (int i = 0; i < nc && !ok; ++i) { Mask m = cores[i]; m.set(y[i]); ok = m.has(h[0]) && m.has(h[1]) && m.has(h[2]); }
            miss += !ok;
        }
        best = std::min(best, miss);
        int i = 0;
        while (i < nc && ++y[i] == v) y[i++] = 0;
        if (i == nc) break;
    }
    if (best != e.misses || !e.optimal || g.misses < best) throw std::runtime_error("selftest: exact fill is not optimal");
    if (e.misses < fp.holes - fp.capacity()) throw std::runtime_error("selftest: capacity bound violated");
}

// A new folder <program>_<what>_<process>_<n> in the temporary folder. It is not deleted.
static fs::path newTemporaryFolder(const std::string& what, const std::string& prefix = identity::PROGRAM);

// A folder that no other self-test uses (N1-20): the given one, or a new one in the temporary folder. It is not deleted.
static fs::path selftestFolder(const std::string& given) {
    if (!given.empty()) {
        fs::create_directories(toPath(given));
        for (const std::string& name : {std::string(identity::SELFTEST_PREFIX) + "_stage5_selftest", std::string(identity::SELFTEST_PREFIX) + "_stage6_selftest"})
            if (fs::exists(toPath(given) / name)) throw std::runtime_error("the folder of --dir already holds a self-test");
        return toPath(given);
    }
    return newTemporaryFolder("selftest", identity::SELFTEST_PREFIX);      // the stored references name covsearch_selftest_<process>_<n>
}

static fs::path newTemporaryFolder(const std::string& what, const std::string& prefix) {
#ifdef _WIN32
    const unsigned long process = GetCurrentProcessId();
#else
    const unsigned long process = (unsigned long)getpid();
#endif
    for (int n = 1; n <= 10000; ++n) {
        fs::path p = fs::temp_directory_path() / (prefix + "_" + what + "_" + std::to_string(process) + "_" + std::to_string(n));
        if (fs::create_directory(p)) return p;   // false if it exists
    }
    throw std::runtime_error("no free folder for the " + what);
}

static int runSelftest(u64 seed, const fs::path& folder) {
    for (u64 s = seed; s < seed + 8; ++s) {
        selftestState<3>(9, 4, 12, s, 300);
        selftestState<3>(17, 6, 30, s, 150);
        selftestState<3>(70, 9, 20, s, 25);
        selftestState<3>(61, 14, 70, s, 25);
        selftestState<2>(13, 4, 13, s, 300);
        selftestState<2>(66, 8, 80, s, 60);
        selftestStage5(s, folder);
        selftestStage6(s, folder);
    }
    for (u64 s = seed; s < seed + 300; ++s) selftestFill(s);
    // phase 3, O7: State::rebuild must give the same state as clear + push, including the uncovered-list order
    for (u64 s = seed; s < seed + 40; ++s) {
        Rng r(s);
        int v = 10 + (int)r.below(40), k = 4 + (int)r.below(std::min(v - 5, 14)), b = 1 + (int)r.below(60);
        State<3> A(v, k, b + 2), B(v, k, b + 2);
        std::vector<u8> rows;
        for (int i = 0; i < b; ++i) { Mask m; for (int n = 0; n < k;) { int p = (int)r.below(v); if (!m.has(p)) { m.set(p); ++n; } } for (int p = 0; p < v; ++p) if (m.has(p)) rows.push_back((u8)p); }
        bool keep = s % 2 == 1;
        if (keep) for (u32 c = 0; c < A.ncells; c += 7) { A.cell[c].w = B.cell[c].w = 1 + (i32)(c % 5); }
        A.clear(!keep);
        for (int i = 0; i < b; ++i) A.push(&rows[(size_t)i * k]);
        B.rebuild(rows.data(), b, !keep);
        bool same = A.b == B.b && A.unc == B.unc && A.loss == B.loss && A.pts == B.pts && A.inc == B.inc;
        for (u32 c = 0; c < A.ncells && same; ++c) same = A.cell[c].cnt == B.cell[c].cnt && A.cell[c].own == B.cell[c].own && A.cell[c].w == B.cell[c].w;
        for (int p = 0; p < v && same; ++p) same = A.ucnt[p] == B.ucnt[p];
        if (!same) throw std::runtime_error("selftest: rebuild differs from clear + push");
        if (!keep) B.audit();   // with hand-set weights the heavy list is not maintained, so only the reset case is audited
    }
    // phase 3: the bitset direct check against the plain scan, on random block sets with and without holes
    for (u64 s = seed; s < seed + 200; ++s) {
        Rng r(s);
        int v = 8 + (int)r.below(40), k = 3 + (int)r.below(std::min(v - 3, 12)), b = 1 + (int)r.below(150), t = 2 + (int)r.below(2);
        if (k < t) continue;
        Cover c;
        for (int i = 0; i < b; ++i) { Mask m; Block blk; for (int n = 0; n < k;) { int p = (int)r.below(v); if (!m.has(p)) { m.set(p); ++n; } } for (int p = 0; p < v; ++p) if (m.has(p)) blk.push_back((u8)p); c.push_back(blk); }
        if (bitsetUncovered(c, v, k, t) != naiveUncovered(c, v, k, t)) throw std::runtime_error("selftest: bitset direct check differs");
    }
    std::printf("selftest passed\n");
    return 0;
}

static void usage() {
    std::printf("%s %s  %s  %s\n\n", identity::NAME, identity::VERSION, identity::COPYRIGHT, identity::LICENCE);
    std::puts(helpText(identity::PROGRAM).c_str());
}

// The name of the processor, from CPUID; "unknown" if there is none.
static std::string processorName() {
    char s[49] = {};
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    int r[4];
    __cpuid(r, (int)0x80000000);
    if ((unsigned)r[0] < 0x80000004u) return "unknown";
    for (int i = 0; i < 3; ++i) { __cpuid(r, (int)(0x80000002u + i)); std::memcpy(s + 16 * i, r, 16); }
#elif defined(__x86_64__) || defined(__i386__)
    unsigned a, b, c, d;
    if (!__get_cpuid(0x80000000u, &a, &b, &c, &d) || a < 0x80000004u) return "unknown";
    for (unsigned i = 0; i < 3; ++i) { __get_cpuid(0x80000002u + i, &a, &b, &c, &d); unsigned q[4] = {a, b, c, d}; std::memcpy(s + 16 * i, q, 16); }
#else
    return "unknown";
#endif
    std::string n = s;
    while (!n.empty() && n.back() == ' ') n.pop_back();
    while (!n.empty() && n.front() == ' ') n.erase(n.begin());
    return n.empty() ? "unknown" : n;
}

// The 84 planes of the affine space AG(3,4) on the points 1..64: a covering C(64,16,3) with 84 blocks, which meets the Schonheim bound
// 84. Points: (x,y,z) over GF(4) = {0,1,2,3} (2 = a, 3 = a+1, a*a = a+1) as 1 + 16x + 4y + z. A plane: u.p = c, for the 21 directions u
// whose first coordinate that is not 0 is 1, in the order of (u1,u2,u3), and c = 0..3. Without its last plane, 480 triples are uncovered:
// the triples of that plane that are not on a line. A public and fixed start, close to a covering, which can never become one with 83 blocks.
static std::vector<std::vector<int>> affinePlanes() {
    static const int mul[4][4] = {{0, 0, 0, 0}, {0, 1, 2, 3}, {0, 2, 3, 1}, {0, 3, 1, 2}};
    std::vector<std::vector<int>> planes;
    for (int u1 = 0; u1 < 4; ++u1) for (int u2 = 0; u2 < 4; ++u2) for (int u3 = 0; u3 < 4; ++u3) {
        const int first = u1 ? u1 : u2 ? u2 : u3;
        if (first != 1) continue;
        for (int c = 0; c < 4; ++c) {
            std::vector<int> p;
            for (int x = 0; x < 4; ++x) for (int y = 0; y < 4; ++y) for (int z = 0; z < 4; ++z)
                if ((mul[u1][x] ^ mul[u2][y] ^ mul[u3][z]) == c) p.push_back(1 + 16 * x + 4 * y + z);
            planes.push_back(p);
        }
    }
    if (planes.size() != 84) throw std::runtime_error("internal error: AG(3,4) has 84 planes");
    for (const auto& p : planes) if (p.size() != 16) throw std::runtime_error("internal error: a plane of AG(3,4) has 16 points");
    return planes;
}

struct BenchPart { std::string start; double perSecond; u64 swaps; double seconds; };

// One search of bench: C(64,16,3) with 83 blocks, target 83, lowest target 83. extra: the start. Refuses anything that is not a measurement.
static BenchPart benchSearch(const Options& b, int threads, const fs::path& dir, const std::vector<std::string>& extra, const std::string& start, const std::string& label, int seconds) {
    std::vector<std::string> a = {identity::PROGRAM, "search", "--v", "64", "--k", "16", "--t", "3", "--target", "83", "--lowest-target", "83", "--start", "83",
        "--seed", "1", "--seconds", std::to_string(seconds), "--threads", std::to_string(threads), "--dir", utf8(dir), "--screen", b.text("screen")};
    a.insert(a.end(), extra.begin(), extra.end());
    std::vector<char*> args;
    for (std::string& x : a) args.push_back(x.data());
    const Options o = Options::parse("search", (int)args.size(), args.data(), 2);
    const Config c = readConfig(o);
    if (screen::schonheim(c.v, c.k, c.t) <= c.target) throw std::runtime_error("internal error: the bench target is not below the Schonheim bound");
    const int code = runSearch<3>(c, o, label, "speed test, no covering is possible: 83 blocks, the lower bound is 84");
    if (gStop) throw std::runtime_error("bench was stopped; the numbers are not a measurement");
    if (code != 3) throw std::runtime_error("bench: the search ended with exit code " + std::to_string(code) + ", not 3. The result is not a measurement");
    return {start, gSummary.wall > 0 ? (double)gSummary.steps / gSummary.wall : 0, gSummary.steps, gSummary.wall};
}

// bench (docs/TERMINAL_SCREEN.md, section 5): C(64,16,3), whose Schonheim bound 84 is also its known value, searched with 83 blocks. No
// covering can exist, so none is found and nothing can be a record. Two results in swaps per second, 30 seconds each: a random start of
// seed 1, and the 84 planes of AG(3,4) without the last one (480 uncovered triples). --scale 1: also 1, 2, 4 ... workers, 10 seconds each.
static int runBench(const Options& b) {
    const int hardware = (int)std::thread::hardware_concurrency();
    int threads = (int)b.whole("threads");
    if (threads == 0) threads = std::clamp(hardware, 1, 256);
    fs::path dir;
    if (b.has("dir")) {
        dir = toPath(b.text("dir"));
        if (fs::exists(dir)) throw std::runtime_error("--dir " + b.text("dir") + ": the folder exists; bench needs a new one");
        fs::create_directories(dir);
    } else dir = newTemporaryFolder("bench");
    const fs::path startFile = dir / "start_ag34_83.txt";      // the start of part 2, written once; the search reads it
    {
        std::vector<std::vector<int>> planes = affinePlanes();
        planes.pop_back();
        std::string s;
        for (const auto& p : planes) { for (size_t i = 0; i < p.size(); ++i) s += (i ? " " : "") + std::to_string(p[i]); s += "\n"; }
        FILE* f = openFile(startFile, "wbx");
        if (!f || std::fwrite(s.data(), 1, s.size(), f) != s.size() || std::fclose(f) != 0) throw std::runtime_error("cannot write " + utf8(startFile));
    }
    std::vector<BenchPart> parts;
    parts.push_back(benchSearch(b, threads, dir / "random", {"--init", "random"}, "random", "bench 1 of 2: random start", 30));
    parts.push_back(benchSearch(b, threads, dir / "planes", {"--child", utf8(startFile)}, "ag34_planes_minus_one", "bench 2 of 2: 83 planes of AG(3,4)", 30));
    std::vector<std::pair<int, BenchPart>> scale;
    if (b.flag("scale")) {
        std::vector<int> counts;
        for (int n = 1; n < threads; n *= 2) counts.push_back(n);
        counts.push_back(threads);
        for (int n : counts)
            scale.emplace_back(n, benchSearch(b, n, dir / ("scale_" + std::to_string(n)), {"--init", "random"}, "random", "bench scale: " + std::to_string(n) + " of " + std::to_string(threads) + " workers", 10));
    }
    const std::string cpu = processorName();
    std::printf("\nbench: speed test, no covering is possible (C(64,16,3) with 83 blocks, lower bound 84)\n");
    std::printf("  random start                        %12.0f swaps per second\n", parts[0].perSecond);
    std::printf("  83 planes of AG(3,4), 480 uncovered %12.0f swaps per second\n", parts[1].perSecond);
    std::printf("  %d workers, %d hardware threads, %s, %s %s (%s)\n", threads, hardware, cpu.c_str(), identity::NAME, identity::VERSION, identity::VARIANT);
    if (!scale.empty()) {
        std::printf("\n  workers   swaps per second   gain over one worker\n");
        for (auto& [n, p] : scale) std::printf("  %7d   %16.0f   %20.2f\n", n, p.perSecond, scale[0].second.perSecond > 0 ? p.perSecond / scale[0].second.perSecond : 0);
    }
    std::printf("  folder %s\n", utf8(dir).c_str());
    std::string rows;
    for (auto& [n, p] : scale) {
        char x[160];
        std::snprintf(x, sizeof x, "%s{\"workers\":%d,\"swaps_per_second\":%.0f,\"swaps\":%llu,\"seconds\":%.3f}", rows.empty() ? "" : ",", n, p.perSecond, (unsigned long long)p.swaps, p.seconds);
        rows += x;
    }
    char head[600];
    std::snprintf(head, sizeof head, "{\"event\":\"bench\",\"utc\":\"%s\",\"swaps_per_second\":%.0f,\"swaps\":%llu,\"seconds\":%.3f,\"swaps_per_second_ag34\":%.0f,\"swaps_ag34\":%llu,\"seconds_ag34\":%.3f,"
        "\"cell\":\"C(64,16,3)\",\"blocks\":83,\"lower_bound\":84,\"workers\":%d,\"hardware_threads\":%d,",
        utcNow().c_str(), parts[0].perSecond, (unsigned long long)parts[0].swaps, parts[0].seconds, parts[1].perSecond, (unsigned long long)parts[1].swaps, parts[1].seconds, threads, hardware);
    const std::string json = std::string(head) + "\"processor\":" + jsonStr(cpu) + ",\"program\":" + jsonStr(identity::PROGRAM) + ",\"version\":" + jsonStr(identity::VERSION) +
        ",\"build_variant\":" + jsonStr(identity::VARIANT) + ",\"executable_sha256\":" + jsonStr(identity::executableSha256()) + ",\"scale\":[" + rows + "],\"dir\":" + jsonStr(utf8(dir)) + "}";
    {
        FILE* f = openFile(dir / "bench.json", "wbx");
        const std::string line = json + "\n";
        if (!f || std::fwrite(line.data(), 1, line.size(), f) != line.size() || std::fclose(f) != 0) throw std::runtime_error("cannot write bench.json");
    }
    // The JSON line on the terminal only with --screen plain; into a file or a pipe always. It is also in bench.json.
    if (!screen::stdoutIsTerminal() || b.text("screen") == "plain") std::printf("%s\n", json.c_str());
    else std::printf("  all numbers: %s\n", utf8(dir / "bench.json").c_str());
    return 0;
}

// The arguments are UTF-8.
static int program(int argc, char** argv) try {
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
#ifdef SIGBREAK
    std::signal(SIGBREAK, onSignal);
#endif
    std::string cmd = argc > 1 ? argv[1] : "";
    if (cmd == "selftest") {
        const Options o = Options::parse(cmd, argc, argv, 2);
        return runSelftest((u64)o.whole("seed"), selftestFolder(o.has("dir") ? o.text("dir") : ""));
    }
    if (cmd == "profile") {
        const Options o = Options::parse(cmd, argc, argv, 2);
        int pv = (int)o.whole("pv"), k = (int)o.whole("k"), t = (int)o.whole("t");
        if (pv > MAXV || k < t || k >= pv || k > MAXK) throw std::runtime_error("--pv, --k, --t: need t in {2,3}, t <= k < pv <= 128, k <= 32");
        Cover p = readCover(o.text("parent"), pv, k);
        auto f = t == 3 ? runProfile<3> : runProfile<2>;
        return f(p, pv, k, o.has("out") ? o.text("out") : "", (int)o.whole("top"), (u64)o.whole("nodes"), (u64)o.whole("seed"), (int)o.whole("lowest-target"));
    }
    if (cmd == "bench") return runBench(Options::parse(cmd, argc, argv, 2));
    if (cmd == "--version") { std::printf("%s %s\n", identity::NAME, identity::VERSION); return 0; }
    if (cmd.empty() || cmd == "help" || cmd == "--help" || cmd == "-h") { usage(); return 0; }
    if (cmd != "search") {
        std::fprintf(stderr, "error: unknown command %s. The commands are search, bench, profile, selftest and help\n", validUtf8(cmd).c_str());
        std::fflush(stderr);
        usage();
        return 1;
    }

    const Options o = Options::parse(cmd, argc, argv, 2);
    Config c = readConfig(o);
#ifdef _WIN32
    if (o.text("priority") == "low") SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
#else
    errno = 0;
    if (o.text("priority") == "low" && nice(10) == -1 && errno) std::fprintf(stderr, "note: --priority low: nice() failed; the search runs at normal priority\n");
#endif
    return c.t == 3 ? runSearch<3>(c, o) : runSearch<2>(c, o);
} catch (const std::exception& e) {
    std::fprintf(stderr, "error: %s\n", errorText(e).c_str());
    return 1;
}

#ifdef _MSC_VER
int wmain(int argc, wchar_t** argv) {   // main() would get the arguments in the alphabet of the system only (N1-28)
    std::vector<std::string> text;
    try { for (int i = 0; i < argc; ++i) text.push_back(utf8(argv[i])); }
    catch (const std::exception&) { std::fprintf(stderr, "error: an argument is not valid Unicode\n"); return 1; }
    std::vector<char*> args;
    for (std::string& s : text) args.push_back(s.data());
    args.push_back(nullptr);
    return program(argc, args.data());
}
#else
int main(int argc, char** argv) {      // Linux: the arguments are bytes. As on Windows, only valid UTF-8 is accepted (N1-28)
    for (int i = 0; i < argc; ++i)
        if (validUtf8(argv[i]) != argv[i]) { std::fprintf(stderr, "error: an argument is not valid Unicode\n"); return 1; }
    return program(argc, argv);
}
#endif
