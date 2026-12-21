// Portable metadata for the tweak catalog: ADMX mapping, Windows default, minimum build and source references.
// Pure data + pure functions (no Windows API) so it is unit-tested on any platform.
// "documented" = the exact registry value is described by Microsoft documentation. false = community-known /
// behaviour observed, NOT officially documented: the UI must say so instead of presenting it as official.
#pragma once
#include <string>
#include <vector>
#include <cstring>

namespace bc {

struct TweakMeta {
    const char* id;
    const char* admxFile;      // "" when the value is not backed by a Group Policy template
    const char* admxPolicy;    // policy name inside the ADMX file ("" when none)
    unsigned    minBuild;      // lowest Windows build where the value has an effect
    const char* windowsDefault;// what Windows does when the value is absent (human readable)
    bool        documented;    // value described in Microsoft docs
    const char* source;        // reference URL ("" = none; never invented)
    const char* note;          // short caveat shown in the UI
};

inline const std::vector<TweakMeta>& CatalogMeta() {
    static const std::vector<TweakMeta> m = {
        { "mouse_accel_off", "", "", 10240, "User-selected pointer settings", false, "",
          "Disables Windows pointer acceleration (Enhance pointer precision) for this user; does not change device polling or sensor latency." },
        { "kbd_repeat_fast", "", "", 10240, "User-selected keyboard repeat settings", false, "",
          "Sets the shortest repeat delay and fastest repeat rate. Affects held-key repetition only, not first-keypress latency." },
        { "mouse_trails_off", "", "", 10240, "Mouse trails off", false, "",
          "Disables the visual pointer-trail effect; no measurable input-latency improvement is claimed." },
        { "game_mode",      "", "", 15063, "Game Mode on (auto)", false, "",
          "User setting under HKCU\\Software\\Microsoft\\GameBar; not documented as a stable API." },
        { "power_high",     "", "", 10240, "Balanced plan", true,
          "https://learn.microsoft.com/windows-hardware/design/device-experiences/powercfg-command-line-options",
          "Switches the active power plan to High performance (powercfg scheme 8c5e7fda...)." },
        { "hags",           "", "", 19041, "Driver default (HwSchMode missing)", true,
          "https://devblogs.microsoft.com/directx/hardware-accelerated-gpu-scheduling/",
          "Needs a WDDM 2.7+ driver; reboot required. Benefit depends on GPU/driver." },
        { "windowed_opt",   "", "", 19041, "Off unless set in Settings > Graphics", false, "",
          "Merges SwapEffectUpgradeEnable=1 into DirectXUserGlobalSettings; other keys are preserved." },
        { "gamedvr_user",   "", "", 14393, "Game DVR capture on", false, "",
          "Per-user capture switches; not a policy." },
        { "gamedvr_policy", "GameDVR.admx", "AllowGameDVR", 14393, "Not configured (allowed)", true,
          "https://learn.microsoft.com/windows/client-management/mdm/policy-csp-applicationmanagement",
          "Machine policy; requires administrator. Overrides the user setting." },
        { "bg_apps_policy", "AppPrivacy.admx", "LetAppsRunInBackground", 10240, "Not configured (user choice)", true,
          "https://learn.microsoft.com/windows/client-management/mdm/policy-csp-privacy",
          "Value 2 = force deny. Can stop apps that need background tasks (mail, messengers)." },
        { "do_http_only",   "DeliveryOptimization.admx", "DownloadMode", 10240, "Not configured (peering on LAN)", true,
          "https://learn.microsoft.com/windows/client-management/mdm/policy-csp-deliveryoptimization",
          "Value 0 = HTTP only, no peer-to-peer upload of Windows updates." },
        { "adid_off",       "", "", 10240, "Advertising ID on", false,
          "https://learn.microsoft.com/windows/client-management/mdm/policy-csp-privacy",
          "Per-user value HKCU\\...\\AdvertisingInfo\\Enabled is NOT described by Microsoft docs. The linked page documents only the machine policy DisableAdvertisingId (DisabledByGroupPolicy)." },
        { "svc_diagtrack",  "", "", 10240, "Automatic", false, "",
          "Connected User Experiences and Telemetry. Start type -> Disabled (takes effect after reboot)." },
        { "svc_sysmain",    "", "", 10240, "Automatic", false, "",
          "SysMain (prefetch). Little to gain on SSD systems; disabling can slow app launch on HDD." },
    };
    return m;
}

inline const TweakMeta* FindMeta(const std::string& id) {
    for (const auto& m : CatalogMeta()) if (id == m.id) return &m;
    return nullptr;
}

} // namespace bc
