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

// ---- Phase 2 ----
// The last download that passed SHA-256 in THIS session (never supplied by JavaScript).
bool Updater_GetVerified(std::string& version, std::string& sha256, std::wstring& zipPath);
// Skip Version: remembered in %LOCALAPPDATA%/BLACK_CORE/skipped.json. The version is always the one from the last Check.
Json Updater_SkipCurrent(std::string& err);
Json Updater_ClearSkip();
// Update History (newest first, max 50 entries): result = installed | rolled_back | rollback_failed | failed
void Updater_HistoryAdd(const std::string& from, const std::string& to, const std::string& result, const std::string& detail = "");
Json Updater_History();
} // namespace bc
