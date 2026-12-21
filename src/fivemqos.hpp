// Portable logic for the FiveM QoS (DSCP) policy feature. Pure functions, no Windows API -> unit-tested on any platform.
//
// Why the exe names are DISCOVERED instead of hard-coded:
//   FiveM ships one game executable per GTA build: FiveM_GTAProcess.exe (legacy), FiveM_b2189_GTAProcess.exe,
//   FiveM_b2802_GTAProcess.exe, FiveM_b3258_GTAProcess.exe ... New builds appear over time.
//   Windows policy-based QoS matches an exact exe name (wildcards are NOT accepted), so the program scans the
//   install folder + running processes and creates one policy per exe that really exists on this PC.
//   Every name that reaches the registry must first pass IsFivemExeName() — nothing from JavaScript is ever used.
#pragma once
#include <string>
#include <vector>
#include <utility>
#include <algorithm>
#include <cctype>

namespace bc {

inline std::string QosLower(const std::string& s) {
    std::string o = s;
    std::transform(o.begin(), o.end(), o.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return o;
}

// Accepts (case-insensitive, whole name only):
//   FiveM.exe
//   FiveM_GTAProcess.exe            FiveMGTAProcess.exe
//   FiveM_b<3-5 digits>_GTAProcess.exe   (any game build)
inline bool IsFivemExeName(const std::string& name) {
    if (name.empty() || name.size() > 64) return false;
    for (unsigned char c : name) if (!(std::isalnum(c) || c == '_' || c == '.')) return false;
    const std::string n = QosLower(name);
    if (n == "fivem.exe") return true;
    const std::string prefix = "fivem";
    if (n.compare(0, prefix.size(), prefix) != 0) return false;
    size_t i = prefix.size();
    if (n.compare(i, 2, "_b") == 0) {                                   // optional build tag _b2802
        size_t j = i + 2, digits = 0;
        while (j < n.size() && std::isdigit(static_cast<unsigned char>(n[j]))) { ++j; ++digits; }
        if (digits >= 3 && digits <= 5 && j < n.size() && n[j] == '_') i = j;   // keep the '_' that follows the build number
    }
    if (i < n.size() && n[i] == '_') ++i;                                // optional separator
    return n.compare(i, std::string::npos, "gtaprocess.exe") == 0;
}

// Policy key name under HKLM\SOFTWARE\Policies\Microsoft\Windows\QoS\. Always carries our prefix so we only ever touch our own keys.
inline const char* QosPolicyPrefix() { return "BLACKCORE_FiveM_"; }
inline std::string FivemPolicyName(const std::string& exe) {
    std::string base = exe;
    if (base.size() > 4 && QosLower(base.substr(base.size() - 4)) == ".exe") base.resize(base.size() - 4);
    std::string safe;
    for (unsigned char c : base) safe += (std::isalnum(c) || c == '_') ? static_cast<char>(c) : '_';
    return std::string(QosPolicyPrefix()) + safe;
}
inline bool IsOurPolicyName(const std::string& name) {
    const std::string p = QosPolicyPrefix();
    if (name.size() <= p.size() || name.size() > 100 || name.compare(0, p.size(), p) != 0) return false;
    for (unsigned char c : name) if (!(std::isalnum(c) || c == '_')) return false;
    return true;
}

// DSCP values the UI may request. 46 = Expedited Forwarding (low latency), 34 = AF41 (interactive).
inline bool IsAllowedDscp(int v) { return v == 46 || v == 34; }

// Optional outbound cap for the FiveM executables only (Mbit/s). 0 = no cap (default). Applies to traffic SENT by this PC only.
inline bool IsAllowedThrottleMbps(int v) { return v == 0 || v == 25 || v == 50 || v == 100 || v == 200; }
inline unsigned long long ThrottleBitsPerSecond(int mbps) { return static_cast<unsigned long long>(mbps) * 1000000ULL; }

// The registry values Windows policy-based QoS reads (all REG_SZ). "*" = any. Throttle Rate -1 = no throttling (we NEVER cap the game).
inline std::vector<std::pair<std::string, std::string>> QosPolicyValues(const std::string& exe, int dscp) {
    return {
        { "Version", "1.0" },
        { "Application Name", exe },
        { "Protocol", "*" },
        { "Local Port", "*" },
        { "Local IP", "*" },
        { "Local IP Prefix Length", "*" },
        { "Remote Port", "*" },
        { "Remote IP", "*" },
        { "Remote IP Prefix Length", "*" },
        { "DSCP Value", std::to_string(dscp) },
        { "Throttle Rate", "-1" },
    };
}

// Does a policy read back from the registry match what we asked for?
// throttled=false: every value must match exactly (Throttle Rate -1).
// throttled=true : the cap is written by Windows itself (New-NetQosPolicy), so its stored unit is not assumed here:
//                  every other value must match and Throttle Rate must be a positive number (not -1).
inline bool QosValuesMatch(const std::vector<std::pair<std::string, std::string>>& got, const std::string& exe, int dscp, bool throttled) {
    auto find = [&](const std::string& k, std::string& out) { for (const auto& kv : got) if (kv.first == k) { out = kv.second; return true; } return false; };
    for (const auto& want : QosPolicyValues(exe, dscp)) {
        std::string v; if (!find(want.first, v)) return false;
        if (want.first == "Throttle Rate" && throttled) {
            if (v.empty() || v == "-1") return false;
            for (unsigned char c : v) if (!std::isdigit(c)) return false;
            if (v.find_first_not_of('0') == std::string::npos) return false;
            continue;
        }
        if (v != want.second) return false;
    }
    return true;
}

// Validate + dedupe (case-insensitive) + sort candidate file names coming from the file system / process list.
inline std::vector<std::string> FilterFivemExeNames(const std::vector<std::string>& names) {
    std::vector<std::string> out;
    for (const auto& n : names) {
        if (!IsFivemExeName(n)) continue;
        const std::string l = QosLower(n);
        const bool dup = std::any_of(out.begin(), out.end(), [&](const std::string& x) { return QosLower(x) == l; });
        if (!dup) out.push_back(n);
    }
    std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) { return QosLower(a) < QosLower(b); });
    return out;
}

} // namespace bc
