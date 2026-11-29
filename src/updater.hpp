#pragma once
#include "util.hpp"
#include <atomic>
#include <functional>

namespace bc {
struct DownloadProgress { unsigned long long bytes = 0, total = 0; double speed = 0; };
using ProgressFn = std::function<void(const DownloadProgress&)>;

Json Updater_Info();                                   // static info (no network)
Json Updater_Check(std::string& err);                  // BLOCKING network call: query GitHub Releases (run on a worker thread)
// BLOCKING: download the asset from the last successful Check, verify SHA-256, keep it under LOCALAPPDATA/BLACK_CORE/updates/<ver>/
Json Updater_Download(const ProgressFn& cb, const std::atomic<bool>& cancel, std::string& err);
} // namespace bc
