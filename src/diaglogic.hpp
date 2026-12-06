// Portable decoders / interpretation for diagnostics (pure functions, unit-tested).
#pragma once
#include "json.hpp"
#include <string>

namespace bc {

// Win32PrioritySeparation is a 6-bit field: bits 5-4 = interval, bits 3-2 = length, bits 1-0 = foreground boost.
inline Json DecodePrioritySeparation(int v) {
    Json o = Json::object(); o.set("raw", v);
    if (v < 0) { o.set("source", "windows_default"); o.set("quantum", "default (0x02: short, variable, 3:1 foreground)"); return o; }
    const int interval = (v >> 4) & 3, length = (v >> 2) & 3, boost = v & 3;
    o.set("source", "registry");
    o.set("interval", interval == 1 ? "long" : interval == 2 ? "short" : "default");
    o.set("length",   length == 1 ? "variable" : length == 2 ? "fixed" : "default");
    static const char* kBoost[] = { "foreground:background 1:1", "2:1", "3:1", "3:1" };
    o.set("foregroundBoost", kBoost[boost]);
    return o;
}

// Boost mode index (processor performance boost mode power setting).
inline const char* BoostModeName(long long v) {
    switch (v) { case 0: return "disabled"; case 1: return "enabled"; case 2: return "aggressive"; case 3: return "efficient_enabled";
                 case 4: return "efficient_aggressive"; case 5: return "aggressive_at_guaranteed"; case 6: return "efficient_aggressive_at_guaranteed";
                 default: return "unknown"; }
}

struct Finding { const char* code; const char* severity; };   // severity: info | warn

// Read-only findings for the CPU page. Inputs are the raw values the diagnostics already collect (-1 = unknown).
inline Json CpuFindings(long long boostAc, long long minAc, long long maxAc, int sysResp, int netThrottle, int prioSep, int parked, int cores) {
    Json arr = Json::array();
    auto add = [&](const char* code, const char* sev) { Json f = Json::object(); f.set("code", code); f.set("severity", sev); arr.push(f); };
    if (boostAc == 0) add("BOOST_DISABLED_ON_AC", "warn");
    if (maxAc >= 0 && maxAc < 100) add("MAX_STATE_BELOW_100", "warn");
    if (minAc >= 0 && minAc > 50) add("MIN_STATE_HIGH", "info");
    if (sysResp >= 0 && sysResp != 20) add("SYSTEM_RESPONSIVENESS_CUSTOM", "info");
    if (netThrottle >= 0 && netThrottle != 10) add("NETWORK_THROTTLING_CUSTOM", "info");
    if (prioSep >= 0 && prioSep != 2 && prioSep != 0x26) add("PRIORITY_SEPARATION_CUSTOM", "info");
    if (parked > 0 && cores > 0) add("CORES_PARKED", "info");
    return arr;
}

// GPU power findings (values from DXGI/registry/NVML; -1 = unknown).
inline Json GpuFindings(int hwSchMode, bool hagsOsSupported, long long pcieAspmAc, bool nvidia, int nvmlPState) {
    Json arr = Json::array();
    auto add = [&](const char* code, const char* sev) { Json f = Json::object(); f.set("code", code); f.set("severity", sev); arr.push(f); };
    if (!hagsOsSupported) add("HAGS_NOT_SUPPORTED_BY_OS", "warn");
    else if (hwSchMode == 2) add("HAGS_ON", "info");
    else if (hwSchMode == 1) add("HAGS_OFF", "info");
    else add("HAGS_DRIVER_DEFAULT", "info");
    if (pcieAspmAc > 0) add("PCIE_LINK_STATE_POWER_SAVING", "warn");
    if (nvidia && nvmlPState > 2) add("GPU_IDLE_PSTATE_UNDER_LOAD_CHECK", "info");
    return arr;
}

// Interpret TCP/IP registry values. -1 = absent (Windows default).
inline Json TcpFindings(int tcpAckFreq, int tcpNoDelay, int maxUserPort, int tcpTimedWaitDelay) {
    Json arr = Json::array();
    auto add = [&](const char* code, const char* sev) { Json f = Json::object(); f.set("code", code); f.set("severity", sev); arr.push(f); };
    if (tcpAckFreq >= 0) add("TCP_ACK_FREQUENCY_CUSTOM", "info");
    if (tcpNoDelay >= 0) add("TCP_NODELAY_CUSTOM", "info");
    if (maxUserPort >= 0) add("MAX_USER_PORT_CUSTOM", "info");
    if (tcpTimedWaitDelay >= 0 && tcpTimedWaitDelay < 30) add("TIMED_WAIT_VERY_LOW", "warn");
    return arr;
}

// Safe-to-disable verdict for a service given what is running on top of it. Pure so it is testable.
inline Json ServiceVerdict(bool present, const std::string& state, size_t activeDependents) {
    Json o = Json::object();
    if (!present) { o.set("verdict", "not_installed"); return o; }
    if (activeDependents > 0) { o.set("verdict", "blocked_active_dependents"); o.set("count", static_cast<unsigned>(activeDependents)); return o; }
    o.set("verdict", state == "running" ? "can_change_after_reboot" : "can_change");
    return o;
}

} // namespace bc
