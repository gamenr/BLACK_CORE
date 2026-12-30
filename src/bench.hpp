#pragma once
#include <atomic>
#include "util.hpp"
namespace bc {
// Frame-time benchmark: analyses captures (PresentMon / CapFrameX CSV) placed in %LOCALAPPDATA%\BLACK_CORE\captures.
// The app never injects into or hooks a game. Every run is tagged with the tweaks that were active, so A/B is traceable.
Json Bench_CpuRun(unsigned seconds, std::string& err); // deterministic multi-thread CPU workload; measured locally
// Records the running game with a user-supplied tools\\PresentMon.exe (next to our exe). Blocking.
Json Bench_Record(const std::atomic<bool>& cancel, std::string& err);
Json Bench_Captures();                                                                    // files available for analysis
Json Bench_Analyze(const std::string& file, const std::string& label, std::string& err);  // FPS / 1% low / 0.1% low / frame time, saved as a run
Json Bench_Runs();                                                                        // saved runs, newest first
Json Bench_Compare(const std::string& runA, const std::string& runB, std::string& err);   // A/B with noise threshold + tweak diff
Json Bench_Report(const std::string& runA, const std::string& runB, std::string& err);    // Before/After report: overall verdict + caveats + tweak diff
Json Bench_Export(const std::string& format, const std::string& runA, const std::string& runB, std::string& err);   // "csv"|"json"; both run ids empty = all runs, else the A/B report. Written to exports\bench-export-*.{csv,json}
} // namespace bc
