// Transactional tweak engine.
// Flow for every change: Detect -> Snapshot (write-ahead, atomic) -> Apply -> Verify -> Log -> Revert-able.
// The ONLY things this file can modify are the registry values / power plan listed in the static catalog below.
// No string coming from JavaScript is ever used as a registry path, value name or command line.
#include "tweaks.hpp"
#include "txstore.hpp"
#include "catalogmeta.hpp"
#include "admxparse.hpp"
#include "backuplogic.hpp"
#include "recommend.hpp"
#include <powrprof.h>
#include <vector>
#include <mutex>
#include <algorithm>
#include <memory>
#include <limits>
#include <regex>
#include <fstream>
#include <iterator>
#include <cstring>

namespace bc {
namespace {

struct Op {
    HKEY root; const wchar_t* path; const wchar_t* name;
    DWORD type;            // REG_DWORD or REG_SZ
    DWORD dword;           // target for REG_DWORD
    const wchar_t* sz;     // target for REG_SZ (or token for dxMerge)
    bool dxMerge;          // merge "Key=Val;" token into a semicolon-delimited settings string
};
struct SvcOp { const wchar_t* name; DWORD target; };      // target: SERVICE_DISABLED / SERVICE_DEMAND_START ...
struct Tweak {
    const char* id; const char* category; const char* kind;   // kind: "setting" | "policy"
    int risk;                                                  // 0 safe, 1 moderate, 2 risky
    bool reboot; bool power;
    std::vector<Op> ops;
    std::vector<SvcOp> svcs;                                   // service start-type changes (allowlisted names only)
};

constexpr const wchar_t* kDxToken = L"SwapEffectUpgradeEnable=1;";
const GUID kHighPerf = { 0x8c5e7fda, 0xe8bf, 0x4a96, { 0x9a, 0x85, 0xa6, 0xe2, 0x3a, 0x8c, 0x63, 0x5c } };

const std::vector<Tweak>& Catalog() {
    static const std::vector<Tweak> c = {
        // Registry / Input: current-user Control Panel preferences only. These change
        // pointer acceleration and key-repeat behaviour, not USB polling or hardware latency.
        { "mouse_accel_off", "registry", "setting", 0, false, false, {
            { HKEY_CURRENT_USER, L"Control Panel\\Mouse", L"MouseSpeed", REG_SZ, 0, L"0", false },
            { HKEY_CURRENT_USER, L"Control Panel\\Mouse", L"MouseThreshold1", REG_SZ, 0, L"0", false },
            { HKEY_CURRENT_USER, L"Control Panel\\Mouse", L"MouseThreshold2", REG_SZ, 0, L"0", false } } },
        { "kbd_repeat_fast", "registry", "setting", 1, false, false, {
            { HKEY_CURRENT_USER, L"Control Panel\\Keyboard", L"KeyboardDelay", REG_SZ, 0, L"0", false },
            { HKEY_CURRENT_USER, L"Control Panel\\Keyboard", L"KeyboardSpeed", REG_SZ, 0, L"31", false } } },
        { "mouse_trails_off", "registry", "setting", 0, false, false, {
            { HKEY_CURRENT_USER, L"Control Panel\\Mouse", L"MouseTrails", REG_SZ, 0, L"0", false } } },
        { "game_mode", "performance", "setting", 0, false, false, {
            { HKEY_CURRENT_USER, L"Software\\Microsoft\\GameBar", L"AutoGameModeEnabled", REG_DWORD, 1, nullptr, false },
            { HKEY_CURRENT_USER, L"Software\\Microsoft\\GameBar", L"AllowAutoGameMode", REG_DWORD, 1, nullptr, false } } },
        { "power_high", "performance", "setting", 1, false, true, {} },
        { "hags", "graphics", "setting", 1, true, false, {
            { HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"HwSchMode", REG_DWORD, 2, nullptr, false } } },
        { "windowed_opt", "graphics", "setting", 0, false, false, {
            { HKEY_CURRENT_USER, L"Software\\Microsoft\\DirectX\\UserGpuPreferences", L"DirectXUserGlobalSettings", REG_SZ, 0, kDxToken, true } } },
        { "gamedvr_user", "registry", "setting", 0, false, false, {
            { HKEY_CURRENT_USER, L"System\\GameConfigStore", L"GameDVR_Enabled", REG_DWORD, 0, nullptr, false },
            { HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\GameDVR", L"AppCaptureEnabled", REG_DWORD, 0, nullptr, false } } },
        { "a11y_hotkeys_off", "registry", "setting", 0, false, false, {
            { HKEY_CURRENT_USER, L"Control Panel\\Accessibility\\StickyKeys", L"Flags", REG_SZ, 0, L"506", false },
            { HKEY_CURRENT_USER, L"Control Panel\\Accessibility\\Keyboard Response", L"Flags", REG_SZ, 0, L"122", false },
            { HKEY_CURRENT_USER, L"Control Panel\\Accessibility\\ToggleKeys", L"Flags", REG_SZ, 0, L"58", false } } },
        { "transparency_off", "registry", "setting", 0, false, false, {
            { HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"EnableTransparency", REG_DWORD, 0, nullptr, false } } },
        { "taskbar_endtask", "registry", "setting", 1, false, false, {
            { HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced\\TaskbarDeveloperSettings", L"TaskbarEndTask", REG_DWORD, 1, nullptr, false } } },
        { "menu_delay_short", "registry", "setting", 0, false, false, {
            { HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"MenuShowDelay", REG_SZ, 0, L"100", false } } },
        { "gamedvr_policy", "policy", "policy", 0, false, false, {
            { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\GameDVR", L"AllowGameDVR", REG_DWORD, 0, nullptr, false } } },
        { "bg_apps_policy", "policy", "policy", 1, false, false, {
            { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\AppPrivacy", L"LetAppsRunInBackground", REG_DWORD, 2, nullptr, false } } },
        { "do_http_only", "policy", "policy", 0, false, false, {
            { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\DeliveryOptimization", L"DODownloadMode", REG_DWORD, 0, nullptr, false } } },
        { "recall_snapshots_off", "policy", "policy", 1, false, false, {
            { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsAI", L"DisableAIDataAnalysis", REG_DWORD, 1, nullptr, false } } },
        { "recall_remove", "policy", "policy", 2, true, false, {
            { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsAI", L"AllowRecallEnablement", REG_DWORD, 0, nullptr, false } } },
        { "click_to_do_off", "policy", "policy", 0, false, false, {
            { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsAI", L"DisableClickToDo", REG_DWORD, 1, nullptr, false } } },
        { "edge_startup_boost_off", "policy", "policy", 0, false, false, {
            { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"StartupBoostEnabled", REG_DWORD, 0, nullptr, false } } },
        { "edge_background_off", "policy", "policy", 0, false, false, {
            { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"BackgroundModeEnabled", REG_DWORD, 0, nullptr, false } } },
        { "search_web_off", "registry", "setting", 0, false, false, {
            { HKEY_CURRENT_USER, L"Software\\Policies\\Microsoft\\Windows\\Explorer", L"DisableSearchBoxSuggestions", REG_DWORD, 1, nullptr, false } } },
        { "show_file_ext", "registry", "setting", 0, false, false, {
            { HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"HideFileExt", REG_DWORD, 0, nullptr, false } } },
        { "taskbar_left", "registry", "setting", 0, false, false, {
            { HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"TaskbarAl", REG_DWORD, 0, nullptr, false } } },
        { "widgets_off", "policy", "policy", 0, false, false, {
            { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Dsh", L"AllowNewsAndInterests", REG_DWORD, 0, nullptr, false } } },
        { "telemetry_required", "policy", "policy", 0, false, false, {
            { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection", L"AllowTelemetry", REG_DWORD, 1, nullptr, false } } },
        { "onedrive_off", "policy", "policy", 1, false, false, {
            { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\OneDrive", L"DisableFileSyncNGSC", REG_DWORD, 1, nullptr, false } } },
        { "do_bg_limit", "policy", "policy", 1, false, false, {
            { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\DeliveryOptimization", L"DOPercentageMaxBackgroundBandwidth", REG_DWORD, 20, nullptr, false } } },
        { "adid_off", "privacy", "setting", 0, false, false, {
            { HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\AdvertisingInfo", L"Enabled", REG_DWORD, 0, nullptr, false } } },
        // Services: only the start type is changed (never stopped/deleted); the change takes effect after reboot.
        { "svc_diagtrack", "privacy", "setting", 1, true, false, {}, { { L"DiagTrack", SERVICE_DISABLED } } },
        { "svc_sysmain", "performance", "setting", 1, true, false, {}, { { L"SysMain", SERVICE_DISABLED } } },
    };
    return c;
}
const Tweak* FindTweak(const std::string& id) {
    for (const auto& t : Catalog()) if (id == t.id) return &t;
    return nullptr;
}
bool NeedsAdmin(const Tweak& t) {
    if (!t.svcs.empty()) return true;
    for (const auto& o : t.ops) if (o.root == HKEY_LOCAL_MACHINE) return true;
    return false;
}

// ---------- registry primitives ----------
struct Val {
    bool readOk = true;       // false means the value could not be inspected; never treat that as "not set"
    LONG error = ERROR_SUCCESS;
    bool exists = false;
    bool unsupported = false;
    DWORD type = 0;
    DWORD dword = 0;
    std::wstring sz;
};

Val ReadVal(const Op& op) {
    Val v; HKEY h = nullptr;
    LONG r = RegOpenKeyExW(op.root, op.path, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &h);
    if (r == ERROR_FILE_NOT_FOUND) return v; // missing key is a valid "not configured" state
    if (r != ERROR_SUCCESS) { v.readOk = false; v.error = r; return v; }

    DWORD type = 0, size = 0;
    r = RegQueryValueExW(h, op.name, nullptr, &type, nullptr, &size);
    if (r == ERROR_FILE_NOT_FOUND) { RegCloseKey(h); return v; }
    if (r != ERROR_SUCCESS) {
        v.readOk = false; v.error = r; RegCloseKey(h); return v;
    }

    v.exists = true; v.type = type;
    if (type == REG_DWORD) {
        if (size != sizeof(DWORD)) v.unsupported = true;
        else {
            DWORD value = 0, actual = sizeof(value);
            r = RegQueryValueExW(h, op.name, nullptr, nullptr, reinterpret_cast<LPBYTE>(&value), &actual);
            if (r != ERROR_SUCCESS || actual != sizeof(DWORD)) {
                v.readOk = false; v.error = r == ERROR_SUCCESS ? ERROR_INVALID_DATA : r;
            } else v.dword = value;
        }
    } else if (type == REG_SZ) {
        if (size > 4096 || (size % sizeof(wchar_t)) != 0) v.unsupported = true;
        else {
            std::vector<wchar_t> buf(size / sizeof(wchar_t) + 1, L'\0');
            DWORD actual = size;
            if (size != 0) {
                r = RegQueryValueExW(h, op.name, nullptr, nullptr, reinterpret_cast<LPBYTE>(buf.data()), &actual);
                if (r != ERROR_SUCCESS || actual > size || (actual % sizeof(wchar_t)) != 0) {
                    v.readOk = false; v.error = r == ERROR_SUCCESS ? ERROR_INVALID_DATA : r;
                } else {
                    buf.back() = L'\0';
                    const auto end = std::find(buf.begin(), buf.end(), L'\0');
                    v.sz.assign(buf.begin(), end);
                }
            }
        }
    } else {
        v.unsupported = true; // unknown registry type: refuse to overwrite or delete
    }
    RegCloseKey(h);
    return v;
}

bool WriteVal(const Op& op, DWORD type, DWORD dword, const std::wstring& sz) {
    HKEY h = nullptr;
    LONG open = RegCreateKeyExW(op.root, op.path, 0, nullptr, 0,
        KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY, nullptr, &h, nullptr);
    if (open != ERROR_SUCCESS) return false;
    LONG r;
    if (type == REG_DWORD) {
        r = RegSetValueExW(h, op.name, 0, REG_DWORD,
            reinterpret_cast<const BYTE*>(&dword), sizeof dword);
    } else if (type == REG_SZ) {
        if (sz.size() > (4096 / sizeof(wchar_t)) - 1) { RegCloseKey(h); return false; }
        r = RegSetValueExW(h, op.name, 0, REG_SZ,
            reinterpret_cast<const BYTE*>(sz.c_str()), static_cast<DWORD>((sz.size() + 1) * sizeof(wchar_t)));
    } else {
        RegCloseKey(h); return false;
    }
    if (r == ERROR_SUCCESS) r = RegFlushKey(h);  // force the changed key to stable storage before transaction commit
    RegCloseKey(h);
    if (r != ERROR_SUCCESS) return false;

    // Read-after-write verification: a successful API return alone is not our commit condition.
    Val check = ReadVal(op);
    if (!check.readOk || !check.exists || check.unsupported || check.type != type) return false;
    return type == REG_DWORD ? check.dword == dword : check.sz == sz;
}

bool DeleteVal(const Op& op) {
    HKEY h = nullptr;
    LONG o = RegOpenKeyExW(op.root, op.path, 0, KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY, &h);
    if (o == ERROR_FILE_NOT_FOUND) return true;
    if (o != ERROR_SUCCESS) return false;
    LONG r = RegDeleteValueW(h, op.name);
    if (r == ERROR_SUCCESS) r = RegFlushKey(h);
    RegCloseKey(h);
    if (r != ERROR_SUCCESS && r != ERROR_FILE_NOT_FOUND) return false;
    // Confirm deletion; access errors must not be mistaken for successful removal.
    Val check = ReadVal(op);
    return check.readOk && !check.exists;
}
std::wstring DxMerged(const std::wstring& existing) {
    // keep any other DirectX user settings; replace a conflicting SwapEffectUpgradeEnable entry
    std::wstring out, cur; 
    auto flush = [&] { if (!cur.empty() && cur.rfind(L"SwapEffectUpgradeEnable=", 0) != 0) out += cur + L";"; cur.clear(); };
    for (wchar_t ch : existing) { if (ch == L';') flush(); else cur += ch; }
    flush();
    return out + kDxToken;
}
bool Matches(const Op& op, const Val& v) {
    if (!v.readOk || !v.exists || v.unsupported || v.type != op.type) return false;
    if (op.type == REG_DWORD) return v.dword == op.dword;
    if (op.dxMerge) return v.sz.find(op.sz) != std::wstring::npos;
    return v.sz == op.sz;
}
std::string ShowVal(const Val& v) {
    if (!v.readOk) return "(read error: " + std::to_string(v.error) + ")";
    if (!v.exists) return "(not set)";
    if (v.unsupported) return "(unsupported type)";
    return v.type == REG_DWORD ? std::to_string(v.dword) : Narrow(v.sz);
}
std::string OpLabel(const Op& op) {
    const char* r = op.root == HKEY_LOCAL_MACHINE ? "HKLM" : "HKCU";
    return std::string(r) + "\\" + Narrow(op.path) + "\\" + Narrow(op.name);
}

// ---------- service primitives (start type only) ----------
struct SvcVal { bool readOk = false; LONG error = ERROR_SUCCESS; bool present = false; DWORD start = 0; bool delayed = false; };

const char* SvcStartName(DWORD s) {
    switch (s) { case SERVICE_BOOT_START: return "boot"; case SERVICE_SYSTEM_START: return "system"; case SERVICE_AUTO_START: return "automatic";
                 case SERVICE_DEMAND_START: return "manual"; case SERVICE_DISABLED: return "disabled"; default: return "unknown"; }
}
SvcVal ReadSvc(const SvcOp& op) {
    SvcVal v; SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) { v.error = GetLastError(); return v; }
    SC_HANDLE h = OpenServiceW(scm, op.name, SERVICE_QUERY_CONFIG);
    if (!h) {
        const DWORD e = GetLastError();
        v.error = static_cast<LONG>(e);
        v.readOk = (e == ERROR_SERVICE_DOES_NOT_EXIST);
        CloseServiceHandle(scm); return v;
    }
    DWORD need = 0;
    if (!QueryServiceConfigW(h, nullptr, 0, &need) && GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
        v.error = static_cast<LONG>(GetLastError());
        CloseServiceHandle(h); CloseServiceHandle(scm); return v;
    }
    if (!need || need > 65536) {
        v.error = ERROR_INVALID_DATA;
        CloseServiceHandle(h); CloseServiceHandle(scm); return v;
    }
    std::vector<BYTE> b(need);
    if (!QueryServiceConfigW(h, reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(b.data()), need, &need)) {
        v.error = static_cast<LONG>(GetLastError());
        CloseServiceHandle(h); CloseServiceHandle(scm); return v;
    }
    v.present = true; v.start = reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(b.data())->dwStartType;
    SERVICE_DELAYED_AUTO_START_INFO da{}; DWORD n2 = 0;
    if (!QueryServiceConfig2W(h, SERVICE_CONFIG_DELAYED_AUTO_START_INFO, reinterpret_cast<LPBYTE>(&da), sizeof da, &n2)) {
        v.error = static_cast<LONG>(GetLastError());
        CloseServiceHandle(h); CloseServiceHandle(scm); return v;
    }
    v.delayed = da.fDelayedAutostart != 0;
    v.readOk = true;
    CloseServiceHandle(h); CloseServiceHandle(scm); return v;
}
bool WriteSvc(const SvcOp& op, DWORD start, bool delayed) {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT); if (!scm) return false;
    bool ok = false;
    if (SC_HANDLE h = OpenServiceW(scm, op.name, SERVICE_CHANGE_CONFIG)) {
        ok = ChangeServiceConfigW(h, SERVICE_NO_CHANGE, start, SERVICE_NO_CHANGE, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr) != 0;
        if (ok && start == SERVICE_AUTO_START) {
            SERVICE_DELAYED_AUTO_START_INFO da{ delayed ? TRUE : FALSE };
            ok = ChangeServiceConfig2W(h, SERVICE_CONFIG_DELAYED_AUTO_START_INFO, &da) != 0;
        }
        CloseServiceHandle(h);
    }
    CloseServiceHandle(scm);
    if (!ok) return false;
    const SvcVal check = ReadSvc(op);
    return check.readOk && check.present && check.start == start && (start != SERVICE_AUTO_START || check.delayed == delayed);
}
size_t SvcActiveDependents(const SvcOp& op) {
    // SIZE_MAX means the dependency list could not be inspected; callers must fail closed.
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return (std::numeric_limits<size_t>::max)();
    SC_HANDLE h = OpenServiceW(scm, op.name, SERVICE_ENUMERATE_DEPENDENTS);
    if (!h) { CloseServiceHandle(scm); return (std::numeric_limits<size_t>::max)(); }
    DWORD bytes = 0, count = 0;
    const BOOL first = EnumDependentServicesW(h, SERVICE_ACTIVE, nullptr, 0, &bytes, &count);
    const DWORD e = first ? ERROR_SUCCESS : GetLastError();
    CloseServiceHandle(h); CloseServiceHandle(scm);
    if (first) return count;
    if (e == ERROR_MORE_DATA) return count ? static_cast<size_t>(count) : 1;
    return (std::numeric_limits<size_t>::max)();
}

// ---------- power plan primitives ----------
bool GetActiveScheme(GUID& g) {
    GUID* p = nullptr;
    if (PowerGetActiveScheme(nullptr, &p) != ERROR_SUCCESS || !p) return false;
    g = *p; LocalFree(p); return true;
}
bool SchemeExists(const GUID& want) {
    for (ULONG i = 0; i < 64; ++i) {
        GUID g{}; DWORD sz = sizeof g;
        DWORD r = PowerEnumerate(nullptr, nullptr, nullptr, ACCESS_SCHEME, i, reinterpret_cast<UCHAR*>(&g), &sz);
        if (r != ERROR_SUCCESS) break;
        if (IsEqualGUID(g, want)) return true;
    }
    return false;
}
std::string GuidStr(const GUID& g) { wchar_t b[64]{}; StringFromGUID2(g, b, 64); return Narrow(b); }
bool ParseGuid(const std::string& s, GUID& g) { return CLSIDFromString(Widen(s).c_str(), &g) == S_OK; }
std::string SchemeName(const GUID& g) {
    wchar_t buf[256]{}; DWORD sz = sizeof buf;
    if (PowerReadFriendlyName(nullptr, &g, nullptr, nullptr, reinterpret_cast<PUCHAR>(buf), &sz) == ERROR_SUCCESS && buf[0]) return Narrow(buf);
    return GuidStr(g);
}

// ---------- transaction store ----------
std::mutex g_mx;
// Serialize complete mutation/recovery workflows, including multi-tweak backup restores.
std::recursive_mutex g_operationMx;
std::unique_ptr<TxStore> g_store;
bool g_histWritable = true;   // durable store: checksum + .bak + never overwrites a damaged file
std::string g_histNote;             // non-empty when history had to be recovered / was unreadable (shown in the UI list)
unsigned g_counter = 0;

std::wstring HistPath() { return DataDir() + L"\\history.json"; }
void LoadHist() {
    if (g_store) return;
    g_store = std::make_unique<TxStore>(std::filesystem::path(HistPath()));
    switch (g_store->load()) {
        case TxStore::LoadResult::RecoveredFromBackup:
            g_histNote = "HISTORY_RECOVERED_FROM_BACKUP"; Log("history_recovered_from_backup", g_store->lastError); break;
        case TxStore::LoadResult::Corrupt:
            // Fail closed: never apply/revert Registry changes without a trustworthy write-ahead journal.
            g_histWritable = false;
            g_histNote = "HISTORY_CORRUPT"; Log("history_corrupt", g_store->lastError); break;
        default: break;
    }
    g_histWritable = g_histWritable && g_store->writable();
}
bool HistoryWritable() { return g_store && g_histWritable && g_store->writable(); }
bool SaveHist() { return HistoryWritable() && g_store->save(); }
bool SetStatus(const std::string& txid, const char* status) {
    return g_store && g_store->setField(txid, "status", Json(status));
}
const Json* FindLatest(const std::string& tweak, const char* status) {
    int i = g_store->findLatest(tweak, status);
    return i < 0 ? nullptr : &g_store->at(static_cast<size_t>(i));
}

// HKCU\Control Panel values are only read by Windows at sign-in. After the registry was written (or restored), push the
// values that are NOW in the registry into the running session so the change is effective without signing out.
// SPIF_SENDCHANGE only: the registry already holds the value, so nothing is written twice. A missing value (restored
// to "did not exist") falls back to the Windows default.
int ControlPanelInt(const wchar_t* sub, const wchar_t* name, int fallback) {
    wchar_t buf[32]{}; DWORD sz = sizeof buf - sizeof(wchar_t);
    const std::wstring path = std::wstring(L"Control Panel\\") + sub;
    if (RegGetValueW(HKEY_CURRENT_USER, path.c_str(), name, RRF_RT_REG_SZ, nullptr, buf, &sz) != ERROR_SUCCESS) return fallback;
    wchar_t* end = nullptr; const long v = wcstol(buf, &end, 10);
    return end == buf ? fallback : static_cast<int>(v);
}
void RefreshLiveSession(const char* id) {
    const std::string s = id; bool ok = true;
    if (s == "mouse_accel_off") {
        int m[3] = { ControlPanelInt(L"Mouse", L"MouseThreshold1", 6), ControlPanelInt(L"Mouse", L"MouseThreshold2", 10), ControlPanelInt(L"Mouse", L"MouseSpeed", 1) };
        ok = SystemParametersInfoW(SPI_SETMOUSE, 0, m, SPIF_SENDCHANGE) != FALSE;
    } else if (s == "kbd_repeat_fast") {
        const int d = std::clamp(ControlPanelInt(L"Keyboard", L"KeyboardDelay", 1), 0, 3), r = std::clamp(ControlPanelInt(L"Keyboard", L"KeyboardSpeed", 31), 0, 31);
        ok = SystemParametersInfoW(SPI_SETKEYBOARDDELAY, static_cast<UINT>(d), nullptr, SPIF_SENDCHANGE) != FALSE
          && SystemParametersInfoW(SPI_SETKEYBOARDSPEED, static_cast<UINT>(r), nullptr, SPIF_SENDCHANGE) != FALSE;
    } else if (s == "mouse_trails_off") {
        const int n = std::clamp(ControlPanelInt(L"Mouse", L"MouseTrails", 0), 0, 20);
        ok = SystemParametersInfoW(SPI_SETMOUSETRAILS, static_cast<UINT>(n), nullptr, SPIF_SENDCHANGE) != FALSE;
    } else if (s == "a11y_hotkeys_off") {
        // Read the live struct first so only the flags change (FilterKeys timings are kept).
        STICKYKEYS sk{ sizeof(STICKYKEYS), 0 }; TOGGLEKEYS tk{ sizeof(TOGGLEKEYS), 0 }; FILTERKEYS fk{}; fk.cbSize = sizeof fk;
        ok = SystemParametersInfoW(SPI_GETSTICKYKEYS, sizeof sk, &sk, 0) && SystemParametersInfoW(SPI_GETTOGGLEKEYS, sizeof tk, &tk, 0)
          && SystemParametersInfoW(SPI_GETFILTERKEYS, sizeof fk, &fk, 0);
        if (ok) {
            sk.dwFlags = static_cast<DWORD>(ControlPanelInt(L"Accessibility\\StickyKeys", L"Flags", 510));
            tk.dwFlags = static_cast<DWORD>(ControlPanelInt(L"Accessibility\\ToggleKeys", L"Flags", 62));
            fk.dwFlags = static_cast<DWORD>(ControlPanelInt(L"Accessibility\\Keyboard Response", L"Flags", 126));
            ok = SystemParametersInfoW(SPI_SETSTICKYKEYS, sizeof sk, &sk, SPIF_SENDCHANGE) && SystemParametersInfoW(SPI_SETTOGGLEKEYS, sizeof tk, &tk, SPIF_SENDCHANGE)
              && SystemParametersInfoW(SPI_SETFILTERKEYS, sizeof fk, &fk, SPIF_SENDCHANGE);
        }
    } else if (s == "menu_delay_short") {
        const int d = std::clamp(ControlPanelInt(L"Desktop", L"MenuShowDelay", 400), 0, 4000);
        ok = SystemParametersInfoW(SPI_SETMENUSHOWDELAY, static_cast<UINT>(d), nullptr, SPIF_SENDCHANGE) != FALSE;
    } else if (s == "transparency_off" || s == "taskbar_endtask" || s == "taskbar_left") {
        const wchar_t* area = s == "transparency_off" ? L"ImmersiveColorSet" : L"TraySettings";
        DWORD_PTR res = 0;
        ok = SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(area), SMTO_ABORTIFHUNG, 200, &res) != 0;
    } else return;
    if (!ok) Log("live_refresh_failed", s);   // the registry change is still in place; it then applies at next sign-in
}

bool Restore(const Tweak& t, const Json& tx) {
    // Validate the complete journal snapshot before touching anything. A partial/foreign snapshot is unsafe.
    if (!tx.isObject() || tx.getString("tweak") != t.id || tx.getString("tx").empty()) return false;
    const Json* ops = tx.find("ops");
    const Json* svs = tx.find("svcs");
    if (!ops || !ops->isArray() || ops->size() != t.ops.size()) return false;
    if (!svs || !svs->isArray() || svs->size() != t.svcs.size()) return false;
    for (size_t i = 0; i < ops->size(); ++i) {
        const Json& snap = ops->at(i);
        const Json* existed = snap.find("existed");
        if (!snap.isObject() || !existed || !existed->isBool()) return false;
        if (existed->asBool()) {
            const Json* value = snap.find(t.ops[i].type == REG_DWORD ? "dword" : "sz");
            if (!value || (t.ops[i].type == REG_DWORD ? !value->isNumber() : !value->isString())) return false;
            if (t.ops[i].type == REG_DWORD && (value->asNumber() < 0 || value->asNumber() > 4294967295.0 || std::floor(value->asNumber()) != value->asNumber())) return false;
            if (t.ops[i].type == REG_SZ && value->asString().size() > 2048) return false;
        }
    }
    for (size_t i = 0; i < svs->size(); ++i) {
        const Json& snap = svs->at(i); const Json* existed = snap.find("existed");
        if (!snap.isObject() || !existed || !existed->isBool()) return false;
        if (existed->asBool()) {
            const Json* start = snap.find("start"); const Json* delayed = snap.find("delayed");
            if (!start || !start->isNumber() || !delayed || !delayed->isBool()) return false;
            const double n = start->asNumber();
            if (n < SERVICE_BOOT_START || n > SERVICE_DISABLED || std::floor(n) != n) return false;
        }
    }
    GUID previous{};
    if (t.power) {
        const Json* power = tx.find("powerPrev");
        if (!power || !power->isString() || !ParseGuid(power->asString(), previous) || !SchemeExists(previous)) return false;
    }

    bool ok = true;
    for (size_t i = 0; i < ops->size(); ++i) {
        const Json& snap = ops->at(i); const Op& op = t.ops[i];
        bool restored = false;
        if (snap.getBool("existed")) {
            restored = op.type == REG_DWORD
                ? WriteVal(op, REG_DWORD, static_cast<DWORD>(snap.getNumber("dword")), L"")
                : WriteVal(op, REG_SZ, 0, Widen(snap.getString("sz")));
        } else restored = DeleteVal(op);
        if (!restored) ok = false;
    }
    for (size_t i = 0; i < svs->size(); ++i) {
        const Json& snap = svs->at(i);
        if (!snap.getBool("existed")) continue;
        if (!WriteSvc(t.svcs[i], static_cast<DWORD>(snap.getNumber("start")), snap.getBool("delayed"))) ok = false;
    }
    if (t.power && PowerSetActiveScheme(nullptr, &previous) != ERROR_SUCCESS) ok = false;

    // Verify the restored Registry/service/power state against the journal snapshot.
    for (size_t i = 0; i < ops->size(); ++i) {
        const Json& snap = ops->at(i); const Val now = ReadVal(t.ops[i]);
        if (!now.readOk) { ok = false; continue; }
        if (!snap.getBool("existed")) { if (now.exists) ok = false; }
        else if (!now.exists || now.unsupported || now.type != t.ops[i].type) ok = false;
        else if (t.ops[i].type == REG_DWORD) { if (now.dword != static_cast<DWORD>(snap.getNumber("dword"))) ok = false; }
        else if (now.sz != Widen(snap.getString("sz"))) ok = false;
    }
    for (size_t i = 0; i < svs->size(); ++i) {
        const Json& snap = svs->at(i); const SvcVal now = ReadSvc(t.svcs[i]);
        if (!now.readOk) { ok = false; continue; }
        if (snap.getBool("existed")) {
            if (!now.present || now.start != static_cast<DWORD>(snap.getNumber("start")) || (now.start == SERVICE_AUTO_START && now.delayed != snap.getBool("delayed"))) ok = false;
        }
    }
    if (t.power) { GUID now{}; if (!GetActiveScheme(now) || !IsEqualGUID(now, previous)) ok = false; }
    RefreshLiveSession(t.id);
    return ok;
}
bool IsApplied(const Tweak& t) {
    if (t.power) { GUID g{}; return GetActiveScheme(g) && IsEqualGUID(g, kHighPerf); }
    for (const auto& o : t.ops) if (!Matches(o, ReadVal(o))) return false;
    for (const auto& sv : t.svcs) { SvcVal v = ReadSvc(sv); if (!v.present || v.start != sv.target) return false; }
    return true;
}
bool Available(const Tweak& t, std::string& why) {
    if (t.power && !SchemeExists(kHighPerf)) { why = "unsupported"; return false; }
    if (const TweakMeta* m = FindMeta(t.id)) { std::string r; if (!TweakSupported(*m, GetBuildInfo(), r)) { why = "unsupported"; return false; } }
    for (const auto& sv : t.svcs) { const SvcVal v = ReadSvc(sv); if (!v.readOk) { why = "service_query_failed"; return false; } if (!v.present) { why = "unsupported"; return false; } }
    if (NeedsAdmin(t) && !IsElevated()) { why = "needs_admin"; return false; }
    return true;
}
std::string NewTxId() { return "tx" + std::to_string(static_cast<long long>(std::time(nullptr))) + "-" + std::to_string(GetTickCount64() % 100000) + "-" + std::to_string(++g_counter); }

} // namespace

// ================= public API =================
Json Tweaks_List() {
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    Json out = Json::object(); Json arr = Json::array();
    for (const auto& t : Catalog()) {
        Json o = Json::object(); std::string why;
        o.set("id", t.id); o.set("category", t.category); o.set("kind", t.kind);
        o.set("risk", t.risk); o.set("reboot", t.reboot); o.set("admin", NeedsAdmin(t));
        o.set("applied", IsApplied(t));
        o.set("revertable", FindLatest(t.id, "applied") != nullptr);
        o.set("pending", FindLatest(t.id, "pending") != nullptr);
        bool av = Available(t, why);
        o.set("available", av); o.set("reason", av ? "" : why);
        if (const TweakMeta* m = FindMeta(t.id)) {
            o.set("documented", m->documented); o.set("source", m->source); o.set("minBuild", static_cast<unsigned>(m->minBuild));
        }
        arr.push(o);
    }
    out.set("tweaks", arr); out.set("elevated", IsElevated()); out.set("historyNote", g_histNote); out.set("historyWritable", HistoryWritable());
    return out;
}

Json Tweaks_Preview(const std::string& id, std::string& err) {
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    const Tweak* t = FindTweak(id); if (!t) { err = "UNKNOWN_TWEAK"; return Json(); }
    Json arr = Json::array();
    if (t->power) {
        GUID g{}; Json o = Json::object();
        o.set("target", "Active power plan"); o.set("current", GetActiveScheme(g) ? SchemeName(g) : "(unknown)"); o.set("next", SchemeName(kHighPerf));
        arr.push(o);
    }
    for (const auto& op : t->ops) {
        Val v = ReadVal(op); if (!v.readOk) { err = "REGISTRY_READ_FAILED"; return Json(); } Json o = Json::object();
        o.set("target", OpLabel(op)); o.set("current", ShowVal(v));
        o.set("next", op.type == REG_DWORD ? std::to_string(op.dword) : Narrow(op.dxMerge ? DxMerged(v.sz) : std::wstring(op.sz)));
        arr.push(o);
    }
    for (const auto& sv : t->svcs) {
        SvcVal v = ReadSvc(sv); if (!v.readOk) { err = "SERVICE_QUERY_FAILED"; return Json(); } Json o = Json::object();
        o.set("target", "Service " + Narrow(sv.name) + " start type"); o.set("current", v.present ? SvcStartName(v.start) : "(not installed)");
        o.set("next", SvcStartName(sv.target));
        const size_t dependents = SvcActiveDependents(sv);
        if (dependents == (std::numeric_limits<size_t>::max)()) { err = "SERVICE_DEPENDENCY_CHECK_FAILED"; return Json(); }
        o.set("activeDependents", static_cast<unsigned long long>(dependents));
        arr.push(o);
    }
    Json res = Json::object(); res.set("id", id); res.set("changes", arr); return res;
}

Json Tweaks_Apply(const std::string& id, std::string& err) {
    std::lock_guard<std::recursive_mutex> opLock(g_operationMx);
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    if (!HistoryWritable()) { err = "HISTORY_UNAVAILABLE_FAIL_CLOSED"; return Json(); }
    const Tweak* t = FindTweak(id); if (!t) { err = "UNKNOWN_TWEAK"; return Json(); }
    std::string why;
    if (!Available(*t, why)) { err = why == "needs_admin" ? "ADMIN_REQUIRED" : "UNSUPPORTED"; return Json(); }
    if (FindLatest(id, "pending")) { err = "ROLLBACK_PENDING"; return Json(); }
    if (IsApplied(*t)) { err = "ALREADY_APPLIED"; return Json(); }

    // dependency guard: never change a service while running services depend on it
    for (const auto& sv : t->svcs) {
        const size_t dependents = SvcActiveDependents(sv);
        if (dependents == (std::numeric_limits<size_t>::max)()) { err = "SERVICE_DEPENDENCY_CHECK_FAILED"; return Json(); }
        if (dependents > 0) { err = "SERVICE_HAS_ACTIVE_DEPENDENTS"; return Json(); }
    }

    // 1) snapshot
    Json tx = Json::object(); Json ops = Json::array(); std::vector<Val> before;
    for (const auto& op : t->ops) {
        Val v = ReadVal(op);
        if (!v.readOk) { err = "REGISTRY_READ_FAILED"; return Json(); }
        if (v.unsupported || (v.exists && v.type != op.type)) { err = "UNEXPECTED_EXISTING_VALUE"; return Json(); }
        before.push_back(v);
        Json s = Json::object(); s.set("existed", v.exists);
        if (v.exists) { if (op.type == REG_DWORD) s.set("dword", static_cast<unsigned>(v.dword)); else s.set("sz", Narrow(v.sz)); }
        ops.push(s);
    }
    Json svs = Json::array();
    for (const auto& sv : t->svcs) {
        SvcVal v = ReadSvc(sv); if (!v.readOk || !v.present) { err = "SERVICE_QUERY_FAILED"; return Json(); } Json s = Json::object(); s.set("existed", v.present);
        if (v.present) { s.set("start", static_cast<unsigned>(v.start)); s.set("delayed", v.delayed); }
        svs.push(s);
    }
    tx.set("svcs", svs);
    tx.set("tx", NewTxId()); tx.set("tweak", id); tx.set("time", static_cast<long long>(std::time(nullptr)));
    tx.set("status", "pending"); tx.set("ops", ops);
    if (t->power) { GUID g{}; if (!GetActiveScheme(g)) { err = "SNAPSHOT_FAILED"; return Json(); } tx.set("powerPrev", GuidStr(g)); }
    const std::string txid = tx.getString("tx");
    g_store->push(tx);
    if (!SaveHist()) { g_store->popLast(); err = "HISTORY_WRITE_FAILED"; return Json(); }  // write-ahead must succeed

    // 2) apply
    bool ok = true;
    for (size_t i = 0; i < t->ops.size() && ok; ++i) {
        const Op& op = t->ops[i];
        ok = op.type == REG_DWORD ? WriteVal(op, REG_DWORD, op.dword, L"")
                                  : WriteVal(op, REG_SZ, 0, op.dxMerge ? DxMerged(before[i].sz) : std::wstring(op.sz));
    }
    for (size_t i = 0; i < t->svcs.size() && ok; ++i) ok = WriteSvc(t->svcs[i], t->svcs[i].target, false);
    if (ok && t->power) ok = PowerSetActiveScheme(nullptr, &kHighPerf) == ERROR_SUCCESS;

    // 3) verify (read back)
    if (ok) ok = IsApplied(*t);

    if (!ok) {
        if (Restore(*t, tx)) {
            if (!SetStatus(txid, "failed") || !SaveHist())
                Log("history_write_failed", "after rollback of " + txid);   // disk still says pending: recovery safely retries
            Log("apply_failed_rolled_back", id); err = "APPLY_FAILED"; return Json();
        }
        // Rollback itself failed: some values may still be changed. Keep the transaction "pending"
        // (with its snapshot) so recovery retries it on next launch / via Retry; never claim "failed" here.
        g_store->setField(txid, "error", Json("ROLLBACK_FAILED"));
        if (!SaveHist()) Log("history_write_failed", "after failed rollback of " + txid);
        Log("apply_failed_rollback_failed", id); err = "ROLLBACK_FAILED"; return Json();
    }
    // Commit the applied state only after the registry changes have been verified.
    // If this final write fails, immediately restore the snapshot. The durable on-disk
    // record remains "pending", so startup recovery can safely retry if needed.
    if (!SetStatus(txid, "applied") || !SaveHist()) {
        if (Restore(*t, tx)) {
            SetStatus(txid, "failed");
            if (!SaveHist()) Log("history_write_failed", "after apply commit rollback of " + txid);
            Log("apply_commit_failed_rolled_back", id);
            err = "HISTORY_WRITE_FAILED";
            return Json();
        }
        g_store->setField(txid, "error", Json("ROLLBACK_FAILED_AFTER_HISTORY_WRITE_FAILURE"));
        if (!SaveHist()) Log("history_write_failed", "after failed apply commit rollback of " + txid);
        Log("apply_commit_failed_rollback_failed", id);
        err = "ROLLBACK_FAILED";
        return Json();
    }
    RefreshLiveSession(t->id);
    Log("applied", id);
    Json res = Json::object(); res.set("id", id); res.set("tx", txid); res.set("reboot", t->reboot); return res;
}

Json Tweaks_Revert(const std::string& id, std::string& err) {
    std::lock_guard<std::recursive_mutex> opLock(g_operationMx);
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    if (!HistoryWritable()) { err = "HISTORY_UNAVAILABLE_FAIL_CLOSED"; return Json(); }
    const Tweak* t = FindTweak(id); if (!t) { err = "UNKNOWN_TWEAK"; return Json(); }
    const Json* tx = FindLatest(id, "applied");
    if (!tx) { err = "NOTHING_TO_REVERT"; return Json(); }
    if (NeedsAdmin(*t) && !IsElevated()) { err = "ADMIN_REQUIRED"; return Json(); }
    Json copy = *tx; const std::string txid = copy.getString("tx");

    // Write-ahead marker: if the process exits during restoration, recovery will
    // retry the snapshot restore instead of believing the tweak is still applied.
    if (!SetStatus(txid, "pending") || !SaveHist()) {
        SetStatus(txid, "applied");
        err = "HISTORY_WRITE_FAILED";
        return Json();
    }

    if (!Restore(*t, copy)) {
        g_store->setField(txid, "error", Json("RESTORE_FAILED"));
        if (!SaveHist()) Log("history_write_failed", "after failed revert of " + txid);
        Log("revert_failed", id);
        err = "REVERT_FAILED";
        return Json(); // leave pending: recovery must retry; never claim the state is known
    }

    if (!SetStatus(txid, "reverted") || !SaveHist()) {
        Log("history_write_failed", "after revert of " + txid);
        err = "HISTORY_WRITE_FAILED"; // durable record remains pending; recovery can safely retry
        return Json();
    }
    Log("reverted", id);
    Json res = Json::object(); res.set("id", id); res.set("reboot", t->reboot); return res;
}

Json Tweaks_RevertAll() {
    std::lock_guard<std::recursive_mutex> opLock(g_operationMx);
    { std::lock_guard<std::mutex> lk(g_mx); LoadHist(); if (!HistoryWritable()) { Json blocked = Json::object(); blocked.set("reverted", 0); blocked.set("failed", 0); blocked.set("error", "HISTORY_UNAVAILABLE_FAIL_CLOSED"); return blocked; } }
    int ok = 0, fail = 0;
    for (const auto& t : Catalog()) {
        bool has; { std::lock_guard<std::mutex> lk(g_mx); LoadHist(); has = FindLatest(t.id, "applied") != nullptr; }
        if (!has) continue;
        std::string err; Tweaks_Revert(t.id, err);
        if (err.empty()) ++ok; else ++fail;
    }
    Json r = Json::object(); r.set("reverted", ok); r.set("failed", fail); return r;
}

Json Tweaks_History() {
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    Json arr = Json::array();
    for (size_t i = g_store->size(), n = 0; i-- > 0 && n < 50; ++n) {
        const Json& t = g_store->at(i); Json o = Json::object();
        o.set("tx", t.getString("tx")); o.set("tweak", t.getString("tweak"));
        o.set("time", t.getNumber("time")); o.set("status", t.getString("status"));
        arr.push(o);
    }
    Json r = Json::object(); r.set("history", arr); r.set("historyNote", g_histNote); r.set("historyWritable", HistoryWritable()); return r;
}

Json Tweaks_ExportBackup(std::string& err) {
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    if (!HistoryWritable()) { err = "HISTORY_UNAVAILABLE_FAIL_CLOSED"; return Json(); }
    Json txs = Json::array();
    for (size_t i = 0; i < g_store->size(); ++i) txs.push(g_store->at(i));
    Json doc = Json::object();
    doc.set("format", "black_core_backup"); doc.set("version", 1);
    doc.set("created", static_cast<long long>(std::time(nullptr)));
    doc.set("checksum", TxStore::checksum(txs.dump()));     // same FNV-1a as the history file: detects truncation/edits
    Json st = Json::array();
    for (const auto& t : Catalog()) { Json o = Json::object(); o.set("id", t.id); o.set("applied", IsApplied(t)); st.push(o); }
    doc.set("states", st); doc.set("txs", txs);
    const std::wstring dir = SubDir(L"exports");            // separate from the launcher's "backups" folder (program files)
    const std::wstring file = dir + L"\\history-export-" + std::to_wstring(static_cast<long long>(std::time(nullptr))) + L".json";
    if (!WriteFileAtomic(file, doc.dump())) { Log("export_failed", Narrow(file)); err = "EXPORT_FAILED"; return Json(); }
    Log("exported", Narrow(file));
    Json r = Json::object(); r.set("file", Narrow(file)); r.set("count", static_cast<unsigned long long>(txs.size())); return r;
}

int Tweaks_RecoverPending() {
    std::lock_guard<std::recursive_mutex> opLock(g_operationMx);
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    if (!HistoryWritable()) { Log("recovery_blocked", "history unavailable; manual recovery required"); return -1; }
    bool changed = false; int unresolved = 0;
    for (const auto& txid : g_store->withStatus("pending")) {
        int idx = g_store->indexOf(txid); if (idx < 0) continue;
        Json tx = g_store->at(static_cast<size_t>(idx));          // copy: store is mutated below
        const Tweak* t = FindTweak(tx.getString("tweak"));
        const char* why = nullptr;
        if (!t) why = "UNKNOWN_TWEAK";                            // tweak removed/renamed in this build: cannot undo automatically
        else if (!Restore(*t, tx)) why = "RESTORE_FAILED";        // e.g. needs admin
        if (!why) {
            if (!SetStatus(txid, "rolledback")) { ++unresolved; continue; }
            g_store->setField(txid, "error", Json("")); Log("recovered", txid); changed = true;
        } else {
            // stays pending (never hide a possibly half-applied change); record why + how often we tried
            g_store->setField(txid, "error", Json(why));
            g_store->setField(txid, "attempts", Json(static_cast<int>(tx.getNumber("attempts")) + 1));
            Log("recover_failed", txid + " " + why); ++unresolved; changed = true;
        }
    }
    if (changed && !SaveHist()) Log("history_write_failed", "after recovery");
    return unresolved;
}


// ================= catalog / policy / recovery / backup import =================
namespace {
// caller holds g_mx
std::vector<CurrentState> CurrentStates() {
    LoadHist(); std::vector<CurrentState> v;
    for (const auto& t : Catalog()) v.push_back({ t.id, IsApplied(t), FindLatest(t.id, "applied") != nullptr });
    return v;
}
bool ReadExport(const std::string& name, std::string& text, std::string& err) {
    if (!ValidExportName(name)) { err = "BAD_NAME"; return false; }
    const std::wstring path = SubDir(L"exports") + L"\\" + Widen(name);
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) { err = "BACKUP_NOT_FOUND"; return false; }
    if (fa.nFileSizeHigh != 0 || fa.nFileSizeLow > (16u << 20)) { err = "BACKUP_TOO_LARGE"; return false; }
    if (!ReadFileText(path, text)) { err = "BACKUP_READ_FAILED"; return false; }
    return true;
}
Json PlanToJson(const std::vector<PlanItem>& plan) {
    Json arr = Json::array();
    for (const auto& p : plan) { Json o = Json::object(); o.set("id", p.id); o.set("action", p.action); arr.push(o); }
    return arr;
}
const char* TypeName(DWORD t) { return t == REG_DWORD ? "REG_DWORD" : "REG_SZ"; }

std::string ReadSmallText(const std::wstring& path, size_t cap = 8u << 20) {
    std::ifstream f(path, std::ios::binary); if (!f) return {};
    f.seekg(0, std::ios::end); const auto n = f.tellg(); if (n <= 0 || static_cast<unsigned long long>(n) > cap) return {};
    f.seekg(0, std::ios::beg); return std::string(std::istreambuf_iterator<char>(f), {});
}
std::string XmlDecode(std::string s) {
    const std::pair<const char*, const char*> e[] = {{"&amp;","&"},{"&lt;","<"},{"&gt;",">"},{"&quot;","\""},{"&apos;","'"}};
    for (const auto& p : e) { size_t at=0; while ((at=s.find(p.first,at))!=std::string::npos) { s.replace(at,strlen(p.first),p.second); at+=strlen(p.second); } }
    return s;
}
std::string XmlAttr(const std::string& tag, const char* key) {
    const std::regex re(std::string("(?:^|\\s") + key + R"rx(\s*=\s*"([^"]*)")rx"); std::smatch m;
    return std::regex_search(tag,m,re) ? XmlDecode(m[1].str()) : std::string();
}
std::string AdmlString(const std::string& xml, const std::string& id) {
    if (id.empty()) return {};
    size_t pos=0; std::string attrs, body;
    while(NextElement(xml,"string",pos,attrs,body)) if(XmlAttr(attrs,"id")==id) return XmlDecode(body);
    return {};
}
std::string ResolveAdml(const std::string& ref,const std::string& adml) {
    if(ref.size()<10 || ref.rfind("$(string.",0)!=0 || ref.back()!=')')return ref;
    return AdmlString(adml,ref.substr(9,ref.size()-10));
}
Json ReadAdmxInfo(const TweakMeta& meta) {
    Json o=Json::object(); o.set("parsed",false);
    if(!meta.admxFile[0]||!meta.admxPolicy[0])return o;
    wchar_t win[MAX_PATH]{}; if(!GetWindowsDirectoryW(win,MAX_PATH))return o;
    std::wstring base=std::wstring(win)+L"\\PolicyDefinitions\\"+Widen(meta.admxFile);
    std::string xml=ReadSmallText(base); if(xml.empty())return o;
    std::wstring langDir=std::wstring(win)+L"\\PolicyDefinitions\\en-US\\";
    LANGID lid=GetUserDefaultUILanguage(); wchar_t locale[LOCALE_NAME_MAX_LENGTH]{};
    if(LCIDToLocaleName(MAKELCID(lid,SORT_DEFAULT),locale,LOCALE_NAME_MAX_LENGTH,0)) {
        std::wstring candidate=std::wstring(win)+L"\\PolicyDefinitions\\"+locale+L"\\";
        if(GetFileAttributesW((candidate+Widen(std::string(meta.admxFile,meta.admxFile+strlen(meta.admxFile)-4)+".adml")).c_str())!=INVALID_FILE_ATTRIBUTES)langDir=candidate;
    }
    std::string adml=ReadSmallText(langDir+Widen(std::string(meta.admxFile,meta.admxFile+strlen(meta.admxFile)-4)+".adml"));
    size_t pos=0; std::string attrs, body;
    while(NextElement(xml,"policy",pos,attrs,body)){
        if(XmlAttr(attrs,"name")!=meta.admxPolicy)continue;
        const std::string display=ResolveAdml(XmlAttr(attrs,"displayName"),adml);
        const std::string explain=ResolveAdml(XmlAttr(attrs,"explainText"),adml);
        o.set("parsed",true);o.set("policyName",meta.admxPolicy);o.set("class",XmlAttr(attrs,"class"));o.set("registryKey",XmlAttr(attrs,"key"));o.set("valueName",XmlAttr(attrs,"valueName"));o.set("displayName",display);o.set("explainText",explain);o.set("language",adml.empty()?"unresolved":"en-US-or-user-locale");
        auto block=[&](const char* name){size_t p=0;std::string a,b;return NextElement(body,name,p,a,b)?b:std::string();};
        o.set("enabledValueXml",block("enabledValue"));o.set("disabledValueXml",block("disabledValue"));return o;
    }
    return o;
}
Json ObserveRegistryValue(HKEY root,const wchar_t* path,const wchar_t* name) {
    Json o=Json::object(); DWORD type=0, d=0, cb=sizeof(d); LONG rc=RegGetValueW(root,path,name,RRF_RT_REG_DWORD|RRF_SUBKEY_WOW6464KEY,&type,&d,&cb);
    if(rc==ERROR_SUCCESS){o.set("exists",true);o.set("type","REG_DWORD");o.set("value",static_cast<unsigned>(d));return o;}
    wchar_t b[2048]{};cb=sizeof(b);rc=RegGetValueW(root,path,name,RRF_RT_REG_SZ|RRF_SUBKEY_WOW6464KEY,&type,b,&cb);
    if(rc==ERROR_SUCCESS){o.set("exists",true);o.set("type","REG_SZ");o.set("value",Narrow(b));return o;}
    o.set("exists",false);o.set("error",static_cast<unsigned>(rc));return o;
}
const wchar_t* MdmPolicyPath(const std::string& id) {
    if(id=="gamedvr_policy")return L"SOFTWARE\\Microsoft\\PolicyManager\\current\\device\\ApplicationManagement\\AllowGameDVR";
    if(id=="bg_apps_policy")return L"SOFTWARE\\Microsoft\\PolicyManager\\current\\device\\Privacy\\LetAppsRunInBackground";
    if(id=="do_http_only")return L"SOFTWARE\\Microsoft\\PolicyManager\\current\\device\\DeliveryOptimization\\DODownloadMode";
    if(id=="widgets_off")return L"SOFTWARE\\Microsoft\\PolicyManager\\current\\device\\NewsAndInterests\\AllowNewsAndInterests";
    if(id=="telemetry_required")return L"SOFTWARE\\Microsoft\\PolicyManager\\current\\device\\System\\AllowTelemetry";
    if(id=="onedrive_off")return L"SOFTWARE\\Microsoft\\PolicyManager\\current\\device\\System\\DisableOneDriveFileSync";
    if(id=="do_bg_limit")return L"SOFTWARE\\Microsoft\\PolicyManager\\current\\device\\DeliveryOptimization\\DOPercentageMaxBackgroundBandwidth";
    return nullptr;
}
} // namespace

Json Tweaks_Catalog() {
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    Json out = Json::object(), arr = Json::array(); const BuildInfo bi = GetBuildInfo();
    for (const auto& t : Catalog()) {
        Json o = Json::object(); o.set("id", t.id); o.set("category", t.category); o.set("kind", t.kind);
        o.set("risk", t.risk); o.set("reboot", t.reboot); o.set("admin", NeedsAdmin(t));
        if (const TweakMeta* m = FindMeta(t.id)) {
            std::string why; o.set("supported", TweakSupported(*m, bi, why)); o.set("unsupportedReason", why);
            o.set("minBuild", static_cast<unsigned>(m->minBuild)); o.set("windowsDefault", m->windowsDefault);
            o.set("documented", m->documented); o.set("source", m->source); o.set("note", m->note);
            o.set("admxFile", m->admxFile); o.set("admxPolicy", m->admxPolicy);
            o.set("recommended", RecommendationJson(*m, t.risk, t.reboot));
        }
        Json ops = Json::array();
        for (const auto& op : t.ops) {
            Json x = Json::object(); x.set("path", OpLabel(op)); x.set("type", TypeName(op.type));
            x.set("target", op.type == REG_DWORD ? std::to_string(op.dword) : Narrow(op.sz));
            x.set("merge", op.dxMerge); x.set("current", ShowVal(ReadVal(op))); ops.push(x);
        }
        o.set("registry", ops);
        Json svs = Json::array();
        for (const auto& sv : t.svcs) { SvcVal v = ReadSvc(sv); Json x = Json::object(); x.set("name", Narrow(sv.name)); x.set("current", v.present ? SvcStartName(v.start) : "(not installed)"); x.set("target", SvcStartName(sv.target)); svs.push(x); }
        o.set("services", svs); o.set("power", t.power);
        arr.push(o);
    }
    out.set("entries", arr); out.set("count", static_cast<unsigned>(arr.size()));
    return out;
}

Json Tweaks_PolicyCatalog() {
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    const BuildInfo bi = GetBuildInfo();
    Json out = Json::object(), arr = Json::array();
    out.set("gpedit", EditionHasGpedit(bi.edition)); out.set("edition", bi.edition);
    for (const auto& t : Catalog()) {
        if (std::string(t.kind) != "policy") continue;
        const TweakMeta* m = FindMeta(t.id); if (!m) continue;
        Json o = Json::object(); o.set("id", t.id); o.set("admxFile", m->admxFile); o.set("admxPolicy", m->admxPolicy);
        o.set("documented", m->documented); o.set("source", m->source); o.set("note", m->note);
        o.set("windowsDefault", m->windowsDefault); o.set("recommended", RecommendationJson(*m, t.risk, t.reboot));
        std::string why; o.set("supported", TweakSupported(*m, bi, why));
        Json ops = Json::array(); bool anyExists = false, allMatch = !t.ops.empty(), readError = false;
        for (const auto& op : t.ops) {
            Val v = ReadVal(op); readError = readError || !v.readOk;
            anyExists = anyExists || v.exists; allMatch = allMatch && Matches(op, v);
            Json x = Json::object(); x.set("path", OpLabel(op)); x.set("current", ShowVal(v));
            x.set("target", op.type == REG_DWORD ? std::to_string(op.dword) : Narrow(op.sz)); ops.push(x);
        }
        const bool ours = FindLatest(t.id, "applied") != nullptr;
        // who owns the value? A value we did not write (domain GPO, MDM, another tool) must not be silently overridden.
        const char* state = readError ? "read_error" : (!anyExists ? "not_configured" : (allMatch ? (ours ? "applied_by_app" : "set_externally_same_value") : "set_externally_different_value"));
        o.set("state", state); o.set("conflict", !readError && anyExists && !allMatch && !ours);
        o.set("registry", ops);
        o.set("admx", ReadAdmxInfo(*m));
        Json sources=Json::array();
        for(const auto& op:t.ops){
            Json machine=ObserveRegistryValue(HKEY_LOCAL_MACHINE,op.path,op.name);machine.set("source","HKLM\\SOFTWARE\\Policies");sources.push(machine);
            Json user=ObserveRegistryValue(HKEY_CURRENT_USER,op.path,op.name);user.set("source","HKCU policy mirror");sources.push(user);
            if(const wchar_t* mdm=MdmPolicyPath(t.id)){Json mdmValue=ObserveRegistryValue(HKEY_LOCAL_MACHINE,mdm,L"value");mdmValue.set("source","MDM PolicyManager current device");sources.push(mdmValue);}
            const std::wstring rsop=L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Group Policy\\State\\Machine\\"+std::wstring(op.path);
            Json gp=ObserveRegistryValue(HKEY_LOCAL_MACHINE,rsop.c_str(),op.name);gp.set("source","Group Policy State (machine/RSoP registry)");sources.push(gp);
        }
        o.set("observedSources",sources);
        o.set("precedenceNote","Reports registry observations from HKLM, HKCU mirror and PolicyManager MDM. Windows policy precedence and RSoP are not inferred from registry presence alone.");
        if (!EditionHasGpedit(bi.edition)) o.set("policyNote", "NO_GPEDIT_ON_THIS_EDITION");
        arr.push(o);
    }
    out.set("policies", arr); return out;
}

Json Tweaks_PolicyExport(std::string& err) {
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    if(!HistoryWritable()){err="HISTORY_UNAVAILABLE_FAIL_CLOSED";return Json();}
    Json entries=Json::array();
    for(const auto&t:Catalog())if(std::string(t.kind)=="policy"){Json x=Json::object();x.set("id",t.id);x.set("appliedByApp",IsApplied(t));entries.push(x);}
    Json doc=Json::object();doc.set("format","black_core_policy_state");doc.set("version",1);doc.set("created",static_cast<long long>(std::time(nullptr)));doc.set("checksum",TxStore::checksum(entries.dump()));doc.set("entries",entries);
    const std::wstring file=SubDir(L"exports")+L"\\policy-export-"+std::to_wstring(static_cast<long long>(std::time(nullptr)))+L"-"+std::to_wstring(GetTickCount64())+L".json";
    if(!WriteFileAtomic(file,doc.dump())){err="POLICY_EXPORT_FAILED";return Json();}
    Json out=Json::object();out.set("file",Narrow(file));out.set("name",Narrow(file.substr(file.find_last_of(L"\\")+1)));out.set("count",static_cast<unsigned>(entries.size()));return out;
}

Json Tweaks_PolicyImport(const std::string& name,std::string& err) {
    std::lock_guard<std::recursive_mutex> opLock(g_operationMx);
    if(name.size()<20||name.size()>80||name.rfind("policy-export-",0)!=0||name.compare(name.size()-5,5,".json")!=0||name.find("..")!=std::string::npos||name.find_first_of("/\\:")!=std::string::npos){err="BAD_POLICY_EXPORT_NAME";return Json();}
    std::string raw;const std::wstring path=SubDir(L"exports")+L"\\"+Widen(name);if(!ReadFileText(path,raw)||raw.size()>(1u<<20)){err="POLICY_EXPORT_NOT_FOUND_OR_TOO_LARGE";return Json();}
    Json doc;if(!Json::parse(raw,doc,1u<<20)||!doc.isObject()||doc.getString("format")!="black_core_policy_state"||doc.getNumber("version")!=1){err="POLICY_EXPORT_INVALID";return Json();}
    const Json* entries=doc.find("entries");if(!entries||!entries->isArray()||entries->size()>64||doc.getString("checksum")!=TxStore::checksum(entries->dump())){err="POLICY_EXPORT_CHECKSUM_FAILED";return Json();}
    std::vector<std::pair<std::string,bool>> desired;
    for(size_t i=0;i<entries->size();++i){const Json&x=entries->at(i);const std::string id=x.getString("id");const Json*state=x.find("appliedByApp");const Tweak*t=FindTweak(id);if(!x.isObject()||!state||!state->isBool()||!t||std::string(t->kind)!="policy"){err="POLICY_EXPORT_CONTAINS_INVALID_OR_UNKNOWN_ID";return Json();}if(std::any_of(desired.begin(),desired.end(),[&](const auto&v){return v.first==id;})){err="POLICY_EXPORT_DUPLICATE_ID";return Json();}desired.emplace_back(id,state->asBool());}
    {std::lock_guard<std::mutex>lk(g_mx);LoadHist();if(!HistoryWritable()){err="HISTORY_UNAVAILABLE_FAIL_CLOSED";return Json();}if(!g_store->withStatus("pending").empty()){err="ROLLBACK_PENDING";return Json();}}
    std::string safetyErr;Json safety=Tweaks_ExportBackup(safetyErr);if(!safetyErr.empty()){err="SAFETY_EXPORT_FAILED";return Json();}
    Json results=Json::array();int ok=0,failed=0;
    for(const auto&item:desired){bool current=false;{std::lock_guard<std::mutex>lk(g_mx);LoadHist();const Tweak*t=FindTweak(item.first);current=t&&IsApplied(*t);}std::string e;if(current!=item.second){if(item.second)Tweaks_Apply(item.first,e);else Tweaks_Revert(item.first,e);}Json r=Json::object();r.set("id",item.first);r.set("requestedApplied",item.second);r.set("result",e.empty()?"ok":e);results.push(r);if(e.empty())++ok;else ++failed;}
    Json out=Json::object();out.set("safetyBackup",safety.getString("file"));out.set("results",results);out.set("ok",ok);out.set("failed",failed);if(failed){std::string full=safety.getString("file");const size_t slash=full.find_last_of("/\\");const std::string backupName=slash==std::string::npos?full:full.substr(slash+1);std::string restoreErr;Json rollback=Backup_Restore(backupName,restoreErr);out.set("automaticRollback",restoreErr.empty());if(!restoreErr.empty()){out.set("rollbackError",restoreErr);err="POLICY_IMPORT_FAILED_AND_SAFETY_RESTORE_FAILED";}else err="POLICY_IMPORT_FAILED_SAFETY_BACKUP_RESTORED";}return out;
}

std::vector<std::string> Tweaks_AppliedIds() {
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    std::vector<std::string> ids; for (const auto& t : Catalog()) if (IsApplied(t)) ids.push_back(t.id);
    return ids;
}

Json Tweaks_RecoveryStatus() {
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    Json out = Json::object(), arr = Json::array();
    for (const auto& txid : g_store->withStatus("pending")) {
        int i = g_store->indexOf(txid); if (i < 0) continue;
        const Json& t = g_store->at(static_cast<size_t>(i)); Json o = Json::object();
        o.set("tx", txid); o.set("tweak", t.getString("tweak")); o.set("time", t.getNumber("time"));
        o.set("error", t.getString("error")); o.set("attempts", static_cast<int>(t.getNumber("attempts")));
        arr.push(o);
    }
    out.set("pending", arr); out.set("unresolved", static_cast<unsigned>(arr.size())); out.set("historyNote", g_histNote); out.set("historyWritable", HistoryWritable());
    out.set("canRetry", !arr.size() ? false : true); out.set("elevated", IsElevated());
    return out;
}

Json Backup_List() {
    Json out = Json::object(), arr = Json::array(); std::vector<std::string> names;
    const std::wstring dir = SubDir(L"exports");
    WIN32_FIND_DATAW fd{}; HANDLE h = FindFirstFileW((dir + L"\\history-export-*.json").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) { std::string n = Narrow(fd.cFileName); if (ValidExportName(n)) names.push_back(n); } } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) { return a.size() != b.size() ? a.size() > b.size() : a > b; });   // newest first
    if (names.size() > 30) names.resize(30);
    for (const auto& n : names) {
        Json o = Json::object(); o.set("name", n); std::string text, err; BackupDoc d;
        if (ReadExport(n, text, err) && ValidateBackup(text, d, err)) { o.set("valid", true); o.set("created", d.created); o.set("transactions", static_cast<unsigned long long>(d.txCount)); o.set("tweaks", static_cast<unsigned long long>(d.states.size())); }
        else { o.set("valid", false); o.set("error", err); }
        arr.push(o);
    }
    out.set("backups", arr); return out;
}

Json Backup_Inspect(const std::string& name, std::string& err) {
    std::string text; BackupDoc d;
    if (!ReadExport(name, text, err) || !ValidateBackup(text, d, err)) return Json();
    std::vector<PlanItem> plan; { std::lock_guard<std::mutex> lk(g_mx); plan = PlanRestore(d, CurrentStates()); }
    Json out = Json::object(); out.set("name", name); out.set("created", d.created); out.set("transactions", static_cast<unsigned long long>(d.txCount));
    out.set("plan", PlanToJson(plan)); return out;
}

Json Backup_Restore(const std::string& name, std::string& err) {
    std::lock_guard<std::recursive_mutex> opLock(g_operationMx);
    { std::lock_guard<std::mutex> lk(g_mx); LoadHist(); if (!HistoryWritable()) { err = "HISTORY_UNAVAILABLE_FAIL_CLOSED"; return Json(); } }
    std::string text; BackupDoc d;
    if (!ReadExport(name, text, err) || !ValidateBackup(text, d, err)) return Json();
    std::vector<PlanItem> plan; bool pending = false;
    { std::lock_guard<std::mutex> lk(g_mx); plan = PlanRestore(d, CurrentStates()); pending = !g_store->withStatus("pending").empty(); }
    if (pending) { err = "ROLLBACK_PENDING"; return Json(); }            // never stack changes on top of an unresolved transaction
    bool any = false; for (const auto& p : plan) if (p.action == "apply" || p.action == "revert") any = true;
    Json out = Json::object(), results = Json::array();
    if (any) {
        std::string e2; Json safety = Tweaks_ExportBackup(e2);              // restore point of the CURRENT state first
        if (!e2.empty()) { err = "SAFETY_EXPORT_FAILED"; return Json(); }
        out.set("safetyBackup", safety.getString("file"));
    }
    int ok = 0, failed = 0;
    for (const auto& p : plan) {
        Json r = Json::object(); r.set("id", p.id); r.set("action", p.action);
        if (p.action == "apply" || p.action == "revert") {
            std::string e;
            if (p.action == "apply") Tweaks_Apply(p.id, e); else Tweaks_Revert(p.id, e);
            r.set("result", e.empty() ? "ok" : e); if (e.empty()) ++ok; else ++failed;
        } else r.set("result", "skipped");
        results.push(r);
    }
    out.set("results", results); out.set("ok", ok); out.set("failed", failed); Log("backup_restored", name);
    return out;
}

} // namespace bc
