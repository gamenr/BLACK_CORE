#include "bench.hpp"
#include "autoswitchlogic.hpp"
#include <tlhelp32.h>
#include "benchmark.hpp"
#include "backuplogic.hpp"
#include "benchexport.hpp"
#include <chrono>
#include "tweaks.hpp"
#include <memory>
#include <mutex>
#include <algorithm>
#include <atomic>
#include <thread>
#include <cmath>

namespace bc {
namespace {
std::mutex g_bm; std::unique_ptr<TxStore> g_runs; unsigned g_runCounter = 0;
TxStore& Runs() {   // caller holds g_bm. Durable store: checksum + .bak, damaged files are set aside (never overwritten)
    if (!g_runs) { g_runs = std::make_unique<TxStore>(std::filesystem::path(DataDir() + L"\\benchmarks.json")); g_runs->load(); }
    return *g_runs;
}
std::string CleanLabel(const std::string& in) {
    std::string o; for (char c : in) { if (isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '-' || c == '_') o += c; if (o.size() >= 32) break; }
    return o;
}
FrameStats FromJson(const Json& j) {
    FrameStats s; s.frames = static_cast<size_t>(j.getNumber("frames")); s.avgFps = j.getNumber("avgFps"); s.low1Fps = j.getNumber("low1Fps");
    s.low01Valid = j.getBool("low01Valid"); s.low01Fps = j.getNumber("low01Fps"); s.p99FrameMs = j.getNumber("p99FrameMs"); return s;
}
bool ValidRunId(const std::string& id) { if (id.empty() || id.size() > 64) return false; for (char c : id) if (!(isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_')) return false; return true; }
}

Json Bench_CpuRun(unsigned seconds, std::string& err) {
    if (seconds < 1 || seconds > 10) { err = "BAD_DURATION"; return Json(); }
    const unsigned hw = std::thread::hardware_concurrency();
    const unsigned workers = std::max(1u, std::min(hw ? hw : 1u, 16u));
    std::atomic<bool> start{false};
    std::atomic<unsigned long long> total{0};
    std::vector<std::thread> pool; pool.reserve(workers);
    for (unsigned w = 0; w < workers; ++w) pool.emplace_back([&] {
        unsigned long long local = 0x9E3779B97F4A7C15ULL;
        while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
        unsigned long long n = 0;
        while (std::chrono::steady_clock::now() < until) {
            // Fixed integer-mix workload; unsigned overflow is defined modulo 2^64.
            local ^= local >> 12; local ^= local << 25; local ^= local >> 27;
            local *= 0x2545F4914F6CDD1DULL; ++n;
        }
        total.fetch_add(n, std::memory_order_relaxed);
        (void)local;
    });
    const auto t0 = std::chrono::steady_clock::now(); start.store(true, std::memory_order_release);
    for (auto& t : pool) t.join();
    const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const unsigned long long ops = total.load();
    Json out = Json::object(); out.set("kind", "cpu_integer_mix"); out.set("workers", workers);
    out.set("secondsRequested", seconds); out.set("elapsedSec", elapsed);
    out.set("iterations", ops); out.set("iterationsPerSec", elapsed > 0 ? static_cast<double>(ops) / elapsed : 0.0);
    out.set("score", static_cast<double>(ops) / 1000000.0); out.set("note", "Synthetic CPU throughput score; compare only on the same power mode, thermal state and background workload.");
    return out;
}

Json Bench_Record(const std::atomic<bool>& cancel, std::string& err) {
    wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring dir(self); dir = dir.substr(0, dir.find_last_of(L"\\/"));
    const std::wstring tool = dir + L"\\tools\\PresentMon.exe";
    if (GetFileAttributesW(tool.c_str()) == INVALID_FILE_ATTRIBUTES) { err = "PRESENTMON_MISSING"; return Json(); }
    std::wstring game;                                    // the process that renders, not the FiveM launcher
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W e{}; e.dwSize = sizeof e;
        for (BOOL more = Process32FirstW(snap, &e); more && game.empty(); more = Process32NextW(snap, &e))
            if (!GameProfileForExe(e.szExeFile).empty() && _wcsicmp(e.szExeFile, L"FiveM.exe") != 0) game = e.szExeFile;
        CloseHandle(snap);
    }
    if (game.empty()) { err = "GAME_NOT_RUNNING"; return Json(); }
    const std::string name = "pm-" + std::to_string(static_cast<long long>(std::time(nullptr))) + ".csv";
    const std::wstring out = SubDir(L"captures") + L"\\" + Widen(name);
    // 10 s to switch back to the game, then 60 s of capture; v1 columns match ParseFrameTimes.
    std::wstring cmd = L"\"" + tool + L"\" --process_name \"" + game + L"\" --output_file \"" + out +
        L"\" --delay 10 --timed 60 --terminate_after_timed --v1_metrics --no_console_stats";
    STARTUPINFOW si{}; si.cb = sizeof si; PROCESS_INFORMATION pi{};
    if (!CreateProcessW(tool.c_str(), &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) { err = "PRESENTMON_START_FAILED"; return Json(); }
    DWORD wait = WAIT_TIMEOUT;
    for (int i = 0; i < 180 && wait == WAIT_TIMEOUT && !cancel.load(); ++i) wait = WaitForSingleObject(pi.hProcess, 500);
    DWORD code = 1;
    if (wait == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code); else TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    if (code != 0 || GetFileAttributesW(out.c_str()) == INVALID_FILE_ATTRIBUTES) { err = "CAPTURE_FAILED"; return Json(); }
    Json o = Json::object(); o.set("file", name.c_str()); return o;
}

Json Bench_Captures() {
    Json out = Json::object(), arr = Json::array(); const std::wstring dir = SubDir(L"captures");
    WIN32_FIND_DATAW fd{}; HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd); size_t n = 0;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            const std::string name = Narrow(fd.cFileName); if (!ValidCaptureName(name) || n >= 100) continue;
            Json o = Json::object(); o.set("name", name); o.set("bytes", static_cast<unsigned long long>((static_cast<unsigned long long>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow));
            ULARGE_INTEGER t{}; t.LowPart = fd.ftLastWriteTime.dwLowDateTime; t.HighPart = fd.ftLastWriteTime.dwHighDateTime;
            o.set("modified", static_cast<long long>(t.QuadPart / 10000000ULL) - 11644473600LL);   // FILETIME -> unix seconds
            arr.push(o); ++n;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    out.set("files", arr); return out;
}

Json Bench_Analyze(const std::string& file, const std::string& label, std::string& err) {
    if (!ValidCaptureName(file)) { err = "BAD_NAME"; return Json(); }
    const std::wstring path = SubDir(L"captures") + L"\\" + Widen(file);
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) { err = "CAPTURE_NOT_FOUND"; return Json(); }
    if (fa.nFileSizeHigh != 0 || fa.nFileSizeLow > (64u << 20)) { err = "CAPTURE_TOO_LARGE"; return Json(); }
    std::string text; if (!ReadFileText(path, text)) { err = "CAPTURE_READ_FAILED"; return Json(); }
    std::vector<double> ms; if (!ParseFrameTimes(text, ms, err)) return Json();
    FrameStats st; if (!ComputeFrameStats(ms, st, err)) return Json();
    const std::vector<std::string> applied = Tweaks_AppliedIds();      // outside g_bm: Tweaks_* take their own lock
    Json tw = Json::array(); for (const auto& id : applied) tw.push(Json(id));
    std::lock_guard<std::mutex> lk(g_bm); TxStore& s = Runs();
    Json run = Json::object(); const long long now = static_cast<long long>(std::time(nullptr));
    run.set("tx", "run" + std::to_string(now) + "-" + std::to_string(++g_runCounter)); run.set("status", "finished"); run.set("time", now);
    run.set("file", file); run.set("label", CleanLabel(label)); run.set("stats", StatsToJson(st)); run.set("tweaks", tw);
    s.push(run);
    if (!s.save()) { s.popLast(); err = "BENCH_SAVE_FAILED"; return Json(); }
    return run;
}

Json Bench_Runs() {
    std::lock_guard<std::mutex> lk(g_bm); TxStore& s = Runs(); Json out = Json::object(), arr = Json::array();
    for (size_t i = s.size(), n = 0; i-- > 0 && n < 50; ++n) arr.push(s.at(i));
    out.set("runs", arr); out.set("storeNote", s.lastError); return out;
}

Json Bench_Compare(const std::string& runA, const std::string& runB, std::string& err) {
    if (!ValidRunId(runA) || !ValidRunId(runB)) { err = "BAD_ARGS"; return Json(); }
    std::lock_guard<std::mutex> lk(g_bm); TxStore& s = Runs();
    const int ia = s.indexOf(runA), ib = s.indexOf(runB);
    if (ia < 0 || ib < 0) { err = "RUN_NOT_FOUND"; return Json(); }
    const Json& a = s.at(static_cast<size_t>(ia)); const Json& b = s.at(static_cast<size_t>(ib));
    const Json* sa = a.find("stats"); const Json* sb = b.find("stats"); if (!sa || !sb) { err = "RUN_CORRUPT"; return Json(); }
    Json out = CompareStats(FromJson(*sa), FromJson(*sb));
    out.set("a", runA); out.set("b", runB); out.set("labelA", a.getString("label")); out.set("labelB", b.getString("label"));
    // which tweaks differ between the two runs (so a difference can be attributed, or flagged as unexplained)
    auto ids = [](const Json& r) { std::vector<std::string> v; if (const Json* t = r.find("tweaks")) for (size_t i = 0; i < t->size(); ++i) v.push_back(t->at(i).asString()); return v; };
    const auto ta = ids(a), tb = ids(b); Json added = Json::array(), removed = Json::array();
    for (const auto& x : tb) if (std::find(ta.begin(), ta.end(), x) == ta.end()) added.push(Json(x));
    for (const auto& x : ta) if (std::find(tb.begin(), tb.end(), x) == tb.end()) removed.push(Json(x));
    out.set("tweaksAddedInB", added); out.set("tweaksRemovedInB", removed);
    out.set("sameConditions", added.size() == 0 && removed.size() == 0);
    return out;
}

Json Bench_Report(const std::string& runA, const std::string& runB, std::string& err) {
    if (!ValidRunId(runA) || !ValidRunId(runB)) { err = "BAD_ARGS"; return Json(); }
    std::lock_guard<std::mutex> lk(g_bm); TxStore& s = Runs();
    const int ia = s.indexOf(runA), ib = s.indexOf(runB);
    if (ia < 0 || ib < 0) { err = "RUN_NOT_FOUND"; return Json(); }
    Json rep; if (!BuildBeforeAfterReport(s.at(static_cast<size_t>(ia)), s.at(static_cast<size_t>(ib)), rep, err)) return Json();
    return rep;
}

Json Bench_Export(const std::string& format, const std::string& runA, const std::string& runB, std::string& err) {
    const bool csv = format == "csv"; if (!csv && format != "json") { err = "BAD_ARGS"; return Json(); }
    const bool report = !runA.empty() || !runB.empty();
    if (report && (!ValidRunId(runA) || !ValidRunId(runB))) { err = "BAD_ARGS"; return Json(); }
    std::string text, name; size_t rows = 0;
    {
        std::lock_guard<std::mutex> lk(g_bm); TxStore& s = Runs();
        if (report) {
            const int ia = s.indexOf(runA), ib = s.indexOf(runB); if (ia < 0 || ib < 0) { err = "RUN_NOT_FOUND"; return Json(); }
            Json rep; if (!BuildBeforeAfterReport(s.at(static_cast<size_t>(ia)), s.at(static_cast<size_t>(ib)), rep, err)) return Json();
            text = csv ? ReportToCsv(rep) : rep.dump(); rows = rep.find("metrics") ? rep.find("metrics")->size() : 0;
        } else {
            Json arr = Json::array(); for (size_t i = 0; i < s.size(); ++i) if (s.at(i).getString("status") == "finished") arr.push(s.at(i));
            if (arr.size() == 0) { err = "NO_RUNS"; return Json(); }
            rows = arr.size();
            if (csv) text = RunsToCsv(arr);
            else { Json o = Json::object(); o.set("format", "black_core_bench_export"); o.set("version", 1); o.set("runs", arr); text = o.dump(); }
        }
        static unsigned exportCounter = 0;   // guarded by g_bm
        name = "bench-export-" + std::to_string(static_cast<long long>(std::time(nullptr))) + "-" + std::to_string(++exportCounter) + (csv ? ".csv" : ".json");
    }
    if (!ValidBenchExportName(name)) { err = "EXPORT_FAILED"; return Json(); }
    if (!WriteFileAtomic(SubDir(L"exports") + L"\\" + Widen(name), text)) { Log("bench_export_failed", name); err = "EXPORT_FAILED"; return Json(); }
    Log("bench_exported", name);
    Json out = Json::object(); out.set("name", name); out.set("format", format); out.set("rows", static_cast<unsigned long long>(rows)); out.set("bytes", static_cast<unsigned long long>(text.size()));
    return out;
}

} // namespace bc
