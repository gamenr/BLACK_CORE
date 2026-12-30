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
        { "a11y_hotkeys_off", "", "", 10240, "Accessibility shortcuts on", false, "",
          "Per-user accessibility flags; turns the features off if in use." },
        { "transparency_off", "", "", 10240, "Transparency on", false, "",
          "Visual preference only; very small performance effect." },
        { "taskbar_endtask", "", "", 22631, "End task hidden", false, "",
          "Windows 11 only; ending a task discards unsaved work." },
        { "menu_delay_short", "", "", 10240, "400 ms", false, "",
          "Classic menus only; no frame-rate effect." },
        { "gamedvr_policy", "GameDVR.admx", "AllowGameDVR", 14393, "Not configured (allowed)", true,
          "https://learn.microsoft.com/windows/client-management/mdm/policy-csp-applicationmanagement",
          "Machine policy; requires administrator. Overrides the user setting." },
        { "bg_apps_policy", "AppPrivacy.admx", "LetAppsRunInBackground", 10240, "Not configured (user choice)", true,
          "https://learn.microsoft.com/windows/client-management/mdm/policy-csp-privacy",
          "Value 2 = force deny. Can stop apps that need background tasks (mail, messengers)." },
        { "do_http_only",   "DeliveryOptimization.admx", "DownloadMode", 10240, "Not configured (peering on LAN)", true,
          "https://learn.microsoft.com/windows/client-management/mdm/policy-csp-deliveryoptimization",
          "Value 0 = HTTP only, no peer-to-peer upload of Windows updates." },
        { "recall_snapshots_off", "", "", 26100, "Not configured", true,
          "https://learn.microsoft.com/en-us/windows/client-management/mdm/policy-csp-windowsai",
          "Saved Recall snapshots are deleted; Revert cannot bring them back." },
        { "recall_remove", "", "", 26100, "Recall may be enabled", true,
          "https://learn.microsoft.com/en-us/windows/client-management/mdm/policy-csp-windowsai",
          "Removes Recall and deletes snapshots after reboot; snapshots cannot be restored." },
        { "click_to_do_off", "", "", 26100, "Click to Do on", true,
          "https://learn.microsoft.com/en-us/windows/client-management/mdm/policy-csp-windowsai",
          "May be ignored on some builds." },
        { "edge_startup_boost_off", "MSEdge.admx", "StartupBoostEnabled", 10240, "User setting", true,
          "https://learn.microsoft.com/DeployEdge/microsoft-edge-browser-policies/startupboostenabled",
          "Edge may open more slowly." },
        { "edge_background_off", "MSEdge.admx", "BackgroundModeEnabled", 10240, "User setting", true,
          "https://learn.microsoft.com/DeployEdge/microsoft-edge-browser-policies/backgroundmodeenabled",
          "Edge background apps stop when Edge closes." },
        { "search_web_off", "", "", 19041, "Web suggestions on", false,
          "",
          "Sign out to take effect; may need administrator." },
        { "show_file_ext", "", "", 10240, "Extensions hidden", false,
          "",
          "Reopen File Explorer." },
        { "taskbar_left", "", "", 22000, "Centered", false,
          "",
          "Windows 11 only." },
        { "widgets_off", "NewsAndInterests.admx", "AllowNewsAndInterests", 22000, "Not configured (widgets allowed)", true,
          "https://learn.microsoft.com/windows/client-management/mdm/policy-csp-newsandinterests",
          "Windows 11 only. Turns off the Widgets board for all users." },
        { "telemetry_required", "DataCollection.admx", "AllowTelemetry", 10240, "Not configured (user choice)", true,
          "https://learn.microsoft.com/windows/client-management/mdm/policy-csp-system",
          "Value 1 = required diagnostic data only. No measurable FPS or latency gain is claimed." },
        { "onedrive_off", "SkyDrive.admx", "PreventOnedriveFileSync", 10240, "Not configured (sync allowed)", true,
          "https://learn.microsoft.com/windows/client-management/mdm/policy-csp-system",
          "Stops OneDrive file sync for all users. Do not apply if you rely on OneDrive." },
        { "do_bg_limit", "DeliveryOptimization.admx", "PercentageMaxBackgroundBandwidth", 18362, "Not configured (dynamic)", true,
          "https://learn.microsoft.com/windows/client-management/mdm/policy-csp-deliveryoptimization",
          "Caps background Delivery Optimization downloads at 20% of bandwidth; updates take longer. Does not limit other apps." },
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
