#include "bench.hpp"
#include "benchmark.hpp"
#include "backuplogic.hpp"
#include "benchexport.hpp"
#include <chrono>
#include "tweaks.hpp"
#include <memory>
#include <mutex>
#include <algorithm>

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
