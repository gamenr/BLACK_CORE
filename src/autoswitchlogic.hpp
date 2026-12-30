// Portable state machine for profile auto-switch (no Windows API; unit-tested).
#pragma once
#include <string>
#include <vector>
#include <cwctype>
namespace bc {
inline std::string GameProfileForExe(std::wstring n) {
    for (auto& c : n) c = static_cast<wchar_t>(std::towlower(c));
    if (n == L"valorant-win64-shipping.exe") return "valorant";
    const bool gta = n.rfind(L"fivem_", 0) == 0 && n.find(L"gtaprocess.exe") != std::wstring::npos;
    return (n == L"fivem.exe" || gta) ? "fivem" : "";
}
struct AutoSession {
    std::string profile;                 // empty = no session
    std::vector<std::string> tweaks;     // only what auto-switch itself applied
    int misses = 0;
    bool blocked = false;                // a revert failed: wait for the next game run or app restart
};
enum class AutoAction { None, Apply, Revert };
constexpr int kExitPolls = 3;            // game must be gone this many polls (FiveM restarts itself)
inline AutoAction Tick(AutoSession& s, bool enabled, const std::vector<std::string>& running) {
    if (s.profile.empty()) return enabled && !running.empty() ? AutoAction::Apply : AutoAction::None;
    for (const auto& r : running) if (r == s.profile) { s.misses = 0; s.blocked = false; if (enabled) return AutoAction::None; }
    if (s.blocked) return AutoAction::None;
    if (!enabled) return AutoAction::Revert;            // switched off: undo now
    return ++s.misses >= kExitPolls ? AutoAction::Revert : AutoAction::None;
}
}
