#include "extras.hpp"
#include <shlobj.h>
#include <srrestoreptapi.h>
#include <chrono>
#include <thread>
#include <vector>

namespace bc {
namespace {
std::atomic<unsigned> g_modeGen{ 0 };       // bumps on every change / confirm
std::wstring g_modeDevice;                  // unconfirmed device
std::mutex g_modeMx;

bool Current(const wchar_t* dev, DEVMODEW& m) { m = {}; m.dmSize = sizeof m; return EnumDisplaySettingsW(dev, ENUM_CURRENT_SETTINGS, &m) != FALSE; }
Json Displays() {
    Json arr = Json::array(); DISPLAY_DEVICEW d{}; d.cb = sizeof d;
    for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &d, 0); ++i) {
        DEVMODEW cur, m{}; m.dmSize = sizeof m;
        if (!(d.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) || !Current(d.DeviceName, cur)) continue;
        DWORD best = cur.dmDisplayFrequency;
        for (DWORD k = 0; EnumDisplaySettingsW(d.DeviceName, k, &m); ++k)
            if (m.dmPelsWidth == cur.dmPelsWidth && m.dmPelsHeight == cur.dmPelsHeight && m.dmBitsPerPel == cur.dmBitsPerPel && m.dmDisplayFrequency > best) best = m.dmDisplayFrequency;
        Json o = Json::object(); o.set("device", Narrow(d.DeviceName)); o.set("width", static_cast<unsigned>(cur.dmPelsWidth));
        o.set("height", static_cast<unsigned>(cur.dmPelsHeight)); o.set("hz", static_cast<unsigned>(cur.dmDisplayFrequency)); o.set("maxHz", static_cast<unsigned>(best)); arr.push(o);
    }
    return arr;
}
// Temporary mode first; reverts by itself after 15 s unless confirmed (protects against a black screen).
bool SetRefresh(const std::wstring& dev, DWORD hz) {
    DEVMODEW m; if (!Current(dev.c_str(), m)) return false;
    m.dmDisplayFrequency = hz; m.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL | DM_DISPLAYFREQUENCY;
    if (ChangeDisplaySettingsExW(dev.c_str(), &m, nullptr, CDS_TEST, nullptr) != DISP_CHANGE_SUCCESSFUL) return false;
    if (ChangeDisplaySettingsExW(dev.c_str(), &m, nullptr, 0, nullptr) != DISP_CHANGE_SUCCESSFUL) return false;
    { std::lock_guard<std::mutex> lk(g_modeMx); g_modeDevice = dev; }
    const unsigned gen = ++g_modeGen;
    std::thread([dev, gen] {
        std::this_thread::sleep_for(std::chrono::seconds(15));
        if (g_modeGen.load() == gen) ChangeDisplaySettingsExW(dev.c_str(), nullptr, nullptr, 0, nullptr);
    }).detach();
    return true;
}
bool ConfirmRefresh() {
    std::lock_guard<std::mutex> lk(g_modeMx); DEVMODEW m;
    if (g_modeDevice.empty() || !Current(g_modeDevice.c_str(), m)) return false;
    ++g_modeGen;
    const bool ok = ChangeDisplaySettingsExW(g_modeDevice.c_str(), &m, nullptr, CDS_UPDATEREGISTRY, nullptr) == DISP_CHANGE_SUCCESSFUL;
    g_modeDevice.clear(); return ok;
}

// Startup apps: Run keys, switched the way Task Manager does it (StartupApproved, first byte 2 = on, 3 = off).
const wchar_t* kRun = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
const wchar_t* kOk = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
Json Startup() {
    Json arr = Json::array();
    for (int machine = 0; machine < 2; ++machine) {
        const HKEY root = machine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER; HKEY h;
        if (RegOpenKeyExW(root, kRun, 0, KEY_READ, &h) != ERROR_SUCCESS) continue;
        for (DWORD i = 0;; ++i) {
            wchar_t name[512]; DWORD n = 512; const LONG r = RegEnumValueW(h, i, name, &n, nullptr, nullptr, nullptr, nullptr);
            if (r == ERROR_NO_MORE_ITEMS) break;
            if (r != ERROR_SUCCESS) continue;
            BYTE b[12]{}; DWORD sz = sizeof b;
            const bool off = RegGetValueW(root, kOk, name, RRF_RT_REG_BINARY, nullptr, b, &sz) == ERROR_SUCCESS && (b[0] & 1);
            Json o = Json::object(); o.set("name", Narrow(name)); o.set("machine", machine == 1); o.set("enabled", !off); arr.push(o);
        }
        RegCloseKey(h);
    }
    return arr;
}
bool SetStartup(const std::wstring& name, bool machine, bool enabled, std::string& err) {
    const HKEY root = machine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    if (name.empty() || RegGetValueW(root, kRun, name.c_str(), RRF_RT_ANY, nullptr, nullptr, nullptr) != ERROR_SUCCESS) { err = "NOT_FOUND"; return false; }
    BYTE b[12]{}; b[0] = enabled ? 2 : 3;
    const LONG r = RegSetKeyValueW(root, kOk, name.c_str(), REG_BINARY, b, sizeof b);
    if (r != ERROR_SUCCESS) { err = r == ERROR_ACCESS_DENIED ? "NEEDS_ADMIN" : "WRITE_FAILED"; return false; }
    Log(enabled ? "startup_on" : "startup_off", Narrow(name)); return true;
}
bool RestorePoint(std::string& err) {
    if (!IsElevated()) { err = "NEEDS_ADMIN"; return false; }
    using Fn = BOOL(WINAPI*)(PRESTOREPOINTINFOW, PSTATEMGRSTATUS);
    HMODULE lib = LoadLibraryExW(L"srclient.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const Fn set = lib ? reinterpret_cast<Fn>(GetProcAddress(lib, "SRSetRestorePointW")) : nullptr;
    bool ok = false;
    if (set) {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        RESTOREPOINTINFOW info{}; STATEMGRSTATUS st{};
        info.dwEventType = BEGIN_SYSTEM_CHANGE; info.dwRestorePtType = MODIFY_SETTINGS; lstrcpynW(info.szDescription, L"BLACK//CORE", 64);
        ok = set(&info, &st) != FALSE;
        if (ok) { info.dwEventType = END_SYSTEM_CHANGE; info.llSequenceNumber = st.llSequenceNumber; set(&info, &st); }
        if (SUCCEEDED(co)) CoUninitialize();
    }
    if (lib) FreeLibrary(lib);
    if (!ok) err = "RESTORE_POINT_FAILED";
    return ok;
}
unsigned long long DirSize(const std::wstring& dir, const std::atomic<bool>& cancel, int depth) {
    unsigned long long total = 0; WIN32_FIND_DATAW f{};
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &f); if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        const std::wstring n = f.cFileName;
        if (n == L"." || n == L".." || (f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        if (!(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) total += (static_cast<unsigned long long>(f.nFileSizeHigh) << 32) | f.nFileSizeLow;
        else if (depth < 32) total += DirSize(dir + L"\\" + n, cancel, depth + 1);
    } while (!cancel.load() && FindNextFileW(h, &f));
    FindClose(h); return total;
}
Json DiskUsage(const std::atomic<bool>& cancel) {          // read-only
    Json arr = Json::array(); PWSTR p = nullptr; std::wstring home;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &p)) && p) home = p;
    if (p) CoTaskMemFree(p);
    WIN32_FIND_DATAW f{}; HANDLE h = home.empty() ? INVALID_HANDLE_VALUE : FindFirstFileW((home + L"\\*").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return arr;
    do {
        const std::wstring n = f.cFileName;
        if (n == L"." || n == L".." || !(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        Json o = Json::object(); o.set("name", Narrow(n)); o.set("bytes", DirSize(home + L"\\" + n, cancel, 0)); arr.push(o);
    } while (!cancel.load() && FindNextFileW(h, &f));
    FindClose(h); return arr;
}
Json Health() {
    Json o = Json::object(); ULARGE_INTEGER freeB{}, total{}; wchar_t win[MAX_PATH]{}; GetWindowsDirectoryW(win, MAX_PATH);
    const std::wstring drive = std::wstring(win, 3);
    if (GetDiskFreeSpaceExW(drive.c_str(), &freeB, &total, nullptr)) { o.set("freeGb", freeB.QuadPart / 1073741824.0); o.set("totalGb", total.QuadPart / 1073741824.0); }
    bool reboot = false;
    for (const wchar_t* k : { L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\WindowsUpdate\\Auto Update\\RebootRequired",
                              L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Component Based Servicing\\RebootPending" }) {
        HKEY h; if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, k, 0, KEY_READ, &h) == ERROR_SUCCESS) { reboot = true; RegCloseKey(h); }
    }
    o.set("rebootPending", reboot); o.set("displays", Displays()); return o;
}
}

Json Extras_Run(const std::string& cmd, const Json& a, const std::atomic<bool>& cancel, std::string& err) {
    Json o = Json::object();
    if (cmd == "xHealth") return Health();
    if (cmd == "xSetRefresh") { if (!SetRefresh(Widen(a.getString("device")), static_cast<DWORD>(a.getNumber("hz")))) err = "MODE_FAILED"; }
    else if (cmd == "xKeepRefresh") { if (!ConfirmRefresh()) err = "MODE_FAILED"; }
    else if (cmd == "xStartup") o.set("items", Startup());
    else if (cmd == "xSetStartup") SetStartup(Widen(a.getString("name")), a.getBool("machine"), a.getBool("enabled"), err);
    else if (cmd == "xRestorePoint") RestorePoint(err);
    else if (cmd == "xDiskUsage") o.set("folders", DiskUsage(cancel));
    else err = "UNKNOWN_COMMAND";
    return o;
}
} // namespace bc
