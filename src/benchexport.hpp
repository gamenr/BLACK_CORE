// Benchmark export (CSV / JSON) and Before/After report. Portable (no Windows API) - unit-tested on any platform.
//  * CSV cells that could be read as a spreadsheet formula (= + - @ TAB CR) are neutralised with a leading apostrophe
//  * numbers are written with std::to_chars: locale independent ('.' decimal point, never ',')
//  * the report never calls a result an improvement unless it clears the noise threshold, and lists caveats instead of hiding them
#pragma once
#include "json.hpp"
#include "benchmark.hpp"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <cmath>
#include <string>
#include <vector>

namespace bc {

inline std::string CsvCell(const std::string& in) {
    std::string s = in;
    if (!s.empty() && (s[0] == '=' || s[0] == '+' || s[0] == '-' || s[0] == '@' || s[0] == '\t' || s[0] == '\r')) s.insert(s.begin(), '\'');
    if (s.find_first_of(",\"\n\r") == std::string::npos) return s;
    std::string o = "\""; for (char c : s) { if (c == '"') o += "\"\""; else o += c; } o += '"'; return o;
}
inline std::string CsvNum(double v, int decimals = 3) {
    if (!std::isfinite(v)) return "";
    char b[64]; auto r = std::to_chars(b, b + sizeof b, v, std::chars_format::fixed, decimals);
    return r.ec == std::errc() ? std::string(b, r.ptr) : std::string();
}

// unix seconds -> "YYYY-MM-DDTHH:MM:SSZ" (days-from-civil algorithm; no gmtime, so it is thread safe)
inline std::string UnixToIso(long long t) {
    long long days = t / 86400, rem = t % 86400; if (rem < 0) { rem += 86400; --days; }
    days += 719468; const long long era = (days >= 0 ? days : days - 146096) / 146097;
    const long long doe = days - era * 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long long y = yoe + era * 400; const long long doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    const long long d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9; if (m <= 2) ++y;
    char b[96]; std::snprintf(b, sizeof b, "%04lld-%02lld-%02lldT%02lld:%02lld:%02lldZ", y, m, d, rem / 3600, (rem % 3600) / 60, rem % 60); return b;
}

inline std::string JoinTweaks(const Json& run) {
    std::string o; if (const Json* t = run.find("tweaks")) for (size_t i = 0; i < t->size(); ++i) { if (i) o += ';'; o += t->at(i).asString(); } return o;
}

// `runs` = JSON array of saved runs (as written by Bench_Analyze).
inline std::string RunsToCsv(const Json& runs) {
    std::string o = "run_id,time_utc,label,capture_file,frames,duration_s,avg_fps,avg_frame_ms,median_frame_ms,min_fps,max_fps,p99_frame_ms,low1_fps,low01_fps,stutters,active_tweaks\r\n";
    for (size_t i = 0; i < runs.size(); ++i) {
        const Json& r = runs.at(i); const Json* st = r.find("stats"); if (!st) continue;
        o += CsvCell(r.getString("tx")) + ',' + UnixToIso(static_cast<long long>(r.getNumber("time"))) + ',' + CsvCell(r.getString("label")) + ',' + CsvCell(r.getString("file")) + ',';
        o += CsvNum(st->getNumber("frames"), 0) + ',' + CsvNum(st->getNumber("durationSec")) + ',' + CsvNum(st->getNumber("avgFps")) + ',' + CsvNum(st->getNumber("avgFrameMs")) + ',';
        o += CsvNum(st->getNumber("medianFrameMs")) + ',' + CsvNum(st->getNumber("minFps")) + ',' + CsvNum(st->getNumber("maxFps")) + ',' + CsvNum(st->getNumber("p99FrameMs")) + ',' + CsvNum(st->getNumber("low1Fps")) + ',';
        o += (st->getBool("low01Valid") ? CsvNum(st->getNumber("low01Fps")) : std::string()) + ',' + CsvNum(st->getNumber("stutters"), 0) + ',' + CsvCell(JoinTweaks(r)) + "\r\n";
    }
    return o;
}

inline bool StatsFromJson(const Json& j, FrameStats& s) {
    s = FrameStats(); s.frames = static_cast<size_t>(j.getNumber("frames")); s.durationSec = j.getNumber("durationSec");
    s.avgFps = j.getNumber("avgFps"); s.avgFrameMs = j.getNumber("avgFrameMs"); s.low1Fps = j.getNumber("low1Fps"); s.p99FrameMs = j.getNumber("p99FrameMs");
    s.low01Valid = j.getBool("low01Valid"); s.low01Fps = j.getNumber("low01Fps");
    return s.frames > 0 && s.avgFps > 0 && s.low1Fps > 0 && s.p99FrameMs > 0;
}

inline Json RunSummary(const Json& r, const FrameStats& s) {
    Json o = Json::object(); o.set("id", r.getString("tx")); o.set("label", r.getString("label")); o.set("file", r.getString("file"));
    o.set("time", r.getNumber("time")); o.set("frames", static_cast<unsigned long long>(s.frames)); o.set("durationSec", s.durationSec); return o;
}

// Before (A) / After (B). overall: improved | regressed | mixed | no_significant_change
inline bool BuildBeforeAfterReport(const Json& runA, const Json& runB, Json& out, std::string& err, double noisePct = 3.0) {
    const Json* sa = runA.find("stats"); const Json* sb = runB.find("stats"); FrameStats a, b;
    if (!sa || !sb || !StatsFromJson(*sa, a) || !StatsFromJson(*sb, b)) { err = "RUN_CORRUPT"; return false; }
    if (runA.getString("tx") == runB.getString("tx")) { err = "SAME_RUN"; return false; }
    Json cmp = CompareStats(a, b, noisePct); const Json* metrics = cmp.find("metrics"); int better = 0, worse = 0;
    for (size_t i = 0; metrics && i < metrics->size(); ++i) { const std::string v = metrics->at(i).getString("verdict"); if (v == "better") ++better; else if (v == "worse") ++worse; }
    const char* overall = (better && worse) ? "mixed" : better ? "improved" : worse ? "regressed" : "no_significant_change";
    auto ids = [](const Json& r) { std::vector<std::string> v; if (const Json* t = r.find("tweaks")) for (size_t i = 0; i < t->size(); ++i) v.push_back(t->at(i).asString()); return v; };
    const auto ta = ids(runA), tb = ids(runB); Json added = Json::array(), removed = Json::array();
    for (const auto& x : tb) if (std::find(ta.begin(), ta.end(), x) == ta.end()) added.push(Json(x));
    for (const auto& x : ta) if (std::find(tb.begin(), tb.end(), x) == tb.end()) removed.push(Json(x));
    Json caveats = Json::array();
    if (added.size() == 0 && removed.size() == 0) caveats.push(Json("SAME_TWEAKS_ANY_DIFFERENCE_IS_NOISE_OR_OTHER_FACTORS"));
    if (!(a.low01Valid && b.low01Valid)) caveats.push(Json("LOW01_UNAVAILABLE_UNDER_1000_FRAMES"));
    if (a.frames < 1000 || b.frames < 1000) caveats.push(Json("SHORT_CAPTURE"));
    if (a.durationSec > 0 && b.durationSec > 0 && std::fabs(a.durationSec - b.durationSec) / std::max(a.durationSec, b.durationSec) > 0.5) caveats.push(Json("CAPTURE_LENGTH_DIFFERS_OVER_50_PERCENT"));
    if (runA.getString("file") == runB.getString("file")) caveats.push(Json("SAME_CAPTURE_FILE_USED_FOR_BOTH"));
    caveats.push(Json("SINGLE_RUN_EACH_REPEAT_3_TIMES"));
    out = Json::object(); out.set("a", RunSummary(runA, a)); out.set("b", RunSummary(runB, b)); out.set("metrics", *metrics); out.set("noisePct", noisePct);
    out.set("overall", overall); out.set("tweaksAddedInB", added); out.set("tweaksRemovedInB", removed); out.set("sameConditions", added.size() == 0 && removed.size() == 0);
    out.set("caveats", caveats); return true;
}

inline std::string ReportToCsv(const Json& rep) {
    std::string o = "metric,a,b,delta_pct,verdict,run_a,run_b,overall\r\n";
    const Json* m = rep.find("metrics"); const Json* a = rep.find("a"); const Json* b = rep.find("b");
    for (size_t i = 0; m && i < m->size(); ++i) {
        const Json& r = m->at(i);
        o += CsvCell(r.getString("metric")) + ',' + CsvNum(r.getNumber("a")) + ',' + CsvNum(r.getNumber("b")) + ',' + CsvNum(r.getNumber("deltaPct"), 2) + ',' + CsvCell(r.getString("verdict")) + ',';
        o += CsvCell(a ? a->getString("id") : "") + ',' + CsvCell(b ? b->getString("id") : "") + ',' + CsvCell(rep.getString("overall")) + "\r\n";
    }
    return o;
}

// File names that may be created / read in the exports folder: bench-export-<digits>[-<digits>].csv|json
inline bool ValidBenchExportName(const std::string& n) {
    if (n.size() < 18 || n.size() > 60 || n.rfind("bench-export-", 0) != 0) return false;
    const bool csv = n.compare(n.size() - 4, 4, ".csv") == 0, js = n.compare(n.size() - 5, 5, ".json") == 0; if (!csv && !js) return false;
    const std::string mid = n.substr(13, n.size() - 13 - (csv ? 4 : 5)); if (mid.empty()) return false;
    for (char c : mid) if (!(isdigit(static_cast<unsigned char>(c)) || c == '-')) return false;
    return mid.front() != '-' && mid.back() != '-' && mid.find("--") == std::string::npos;
}

} // namespace bc
