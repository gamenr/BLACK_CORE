// Frame-time statistics (portable, unit-tested). Input: frame times in milliseconds, e.g. from a PresentMon /
// CapFrameX capture. The app does NOT inject into games; it analyses captures the user places in the captures folder.
#pragma once
#include "json.hpp"
#include <vector>
#include <string>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cctype>

namespace bc {

struct FrameStats {
    size_t frames = 0; double durationSec = 0, avgFps = 0, avgFrameMs = 0, medianFrameMs = 0;
    double minFps = 0, maxFps = 0, p99FrameMs = 0, low1Fps = 0, low01Fps = 0;
    bool low01Valid = false; size_t stutters = 0;     // stutter = frame slower than 2x the median
};

// FPS of the slowest `frac` of frames, defined as 1000 / mean(frame time of those frames) (the "average of worst X%" method).
inline double LowFps(std::vector<double> sortedDesc, double frac) {
    size_t n = static_cast<size_t>(std::ceil(static_cast<double>(sortedDesc.size()) * frac));
    if (n < 1) n = 1;
    if (n > sortedDesc.size()) n = sortedDesc.size();
    double s = 0; for (size_t i = 0; i < n; ++i) s += sortedDesc[i];
    return s > 0 ? 1000.0 / (s / static_cast<double>(n)) : 0;
}

inline bool ComputeFrameStats(const std::vector<double>& ms, FrameStats& out, std::string& err) {
    std::vector<double> v; v.reserve(ms.size());
    for (double x : ms) if (std::isfinite(x) && x > 0.0 && x < 10000.0) v.push_back(x);   // drop garbage / >10 s frames
    if (v.size() < 100) { err = "TOO_FEW_FRAMES"; return false; }
    double sum = 0; for (double x : v) sum += x;
    std::sort(v.begin(), v.end(), std::greater<double>());                // slowest first
    FrameStats s; s.frames = v.size(); s.durationSec = sum / 1000.0; s.avgFrameMs = sum / static_cast<double>(v.size());
    s.avgFps = 1000.0 / s.avgFrameMs;
    s.minFps = 1000.0 / v.front(); s.maxFps = 1000.0 / v.back();
    s.medianFrameMs = v.size() % 2 ? v[v.size() / 2] : (v[v.size() / 2 - 1] + v[v.size() / 2]) / 2.0;
    size_t i99 = static_cast<size_t>(std::floor(static_cast<double>(v.size()) * 0.01)); if (i99 >= v.size()) i99 = v.size() - 1;
    s.p99FrameMs = v[i99];                                                 // 99th percentile frame time
    s.low1Fps = LowFps(v, 0.01);
    s.low01Valid = v.size() >= 1000;                                       // 0.1% of <1000 frames is under one frame
    s.low01Fps = s.low01Valid ? LowFps(v, 0.001) : 0;
    for (double x : v) if (x > 2.0 * s.medianFrameMs) ++s.stutters; else break;
    out = s; return true;
}

// Parse a capture. Accepts PresentMon / CapFrameX style CSV (header with MsBetweenPresents / FrameTime / msBetweenPresents,
// ',' or ';' separated) or a plain list with one number per line.
inline bool ParseFrameTimes(const std::string& text, std::vector<double>& out, std::string& err, size_t maxFrames = 2000000) {
    out.clear(); size_t pos = 0; int col = -1; bool header = false, first = true; char sep = ',';
    auto lower = [](std::string s) { for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; };
    while (pos < text.size()) {
        size_t e = text.find('\n', pos); if (e == std::string::npos) e = text.size();
        std::string line = text.substr(pos, e - pos); pos = e + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (first && line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF) line.erase(0, 3);   // UTF-8 BOM
        if (line.empty()) continue;
        if (first) {
            first = false;
            if (std::isalpha(static_cast<unsigned char>(line[0]))) {            // header row
                header = true; sep = line.find(';') != std::string::npos && line.find(',') == std::string::npos ? ';' : ',';
                size_t p = 0; int idx = 0;
                while (p <= line.size()) {
                    size_t q = line.find(sep, p); if (q == std::string::npos) q = line.size();
                    std::string h = lower(line.substr(p, q - p));
                    if (h == "msbetweenpresents" || h == "frametime" || h == "frametime(ms)" || h == "frame time") { col = idx; break; }
                    ++idx; p = q + 1;
                }
                if (col < 0) { err = "NO_FRAMETIME_COLUMN"; return false; }
                continue;
            }
        }
        if (out.size() >= maxFrames) { err = "TOO_MANY_FRAMES"; return false; }
        const char* s = line.c_str();
        if (header) { int idx = 0; size_t p = 0; std::string cell; while (p <= line.size()) { size_t q = line.find(sep, p); if (q == std::string::npos) q = line.size(); if (idx == col) { cell = line.substr(p, q - p); break; } ++idx; p = q + 1; } if (idx != col) continue; s = nullptr; char* end = nullptr; double d = std::strtod(cell.c_str(), &end); if (end != cell.c_str()) out.push_back(d); continue; }
        char* end = nullptr; double d = std::strtod(s, &end); if (end != s) out.push_back(d);
    }
    if (out.empty()) { err = "NO_FRAMES"; return false; }
    return true;
}

inline Json StatsToJson(const FrameStats& s) {
    Json o = Json::object();
    o.set("frames", static_cast<unsigned long long>(s.frames)); o.set("durationSec", s.durationSec);
    o.set("avgFps", s.avgFps); o.set("avgFrameMs", s.avgFrameMs); o.set("medianFrameMs", s.medianFrameMs);
    o.set("minFps", s.minFps); o.set("maxFps", s.maxFps); o.set("p99FrameMs", s.p99FrameMs);
    o.set("low1Fps", s.low1Fps); o.set("low01Valid", s.low01Valid); if (s.low01Valid) o.set("low01Fps", s.low01Fps);
    o.set("stutters", static_cast<unsigned long long>(s.stutters));
    return o;
}

// A/B comparison. Changes under `noisePct` are reported as "within_noise" instead of being sold as an improvement.
inline Json CompareStats(const FrameStats& a, const FrameStats& b, double noisePct = 3.0) {
    auto delta = [](double x, double y) { return x > 0 ? (y - x) / x * 100.0 : 0.0; };
    auto verdict = [&](double d, bool higherBetter) { if (std::fabs(d) < noisePct) return "within_noise"; return ((d > 0) == higherBetter) ? "better" : "worse"; };
    Json o = Json::object(); Json m = Json::array();
    auto row = [&](const char* name, double x, double y, bool hb) { Json r = Json::object(); double d = delta(x, y); r.set("metric", name); r.set("a", x); r.set("b", y); r.set("deltaPct", d); r.set("verdict", verdict(d, hb)); m.push(r); };
    row("avgFps", a.avgFps, b.avgFps, true); row("low1Fps", a.low1Fps, b.low1Fps, true);
    if (a.low01Valid && b.low01Valid) row("low01Fps", a.low01Fps, b.low01Fps, true);
    row("p99FrameMs", a.p99FrameMs, b.p99FrameMs, false);
    o.set("metrics", m); o.set("noisePct", noisePct);
    o.set("note", "Single runs vary; repeat each state 3+ times before trusting a small difference.");
    return o;
}

} // namespace bc
