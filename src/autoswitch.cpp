#include "autoswitch.hpp"
#include "autoswitchlogic.hpp"
#include "profiles.hpp"
#include "tweaks.hpp"
#include <shellapi.h>
#include <tlhelp32.h>
#include <algorithm>
#include <mutex>

namespace bc {
namespace {
constexpr UINT WM_TRAY = WM_APP + 40, WM_WAKE = WM_APP + 41;
constexpr UINT_PTR kTimer = 0xBC01;
enum : UINT { kOpen = 1, kAuto, kRevertAll, kExit };

std::mutex g_mx;                 // guards g_s, g_enabled, g_busy (UI thread + command worker)
AutoSession g_s;
bool g_enabled = false, g_busy = false;
NOTIFYICONDATAW g_icon{};
UINT g_taskbarCreated = 0;

std::wstring Path() { return DataDir() + L"\\autoswitch.json"; }
void Save() {                    // caller holds g_mx
    Json d = Json::object(), a = Json::array();
    for (const auto& t : g_s.tweaks) a.push(Json(t.c_str()));
    d.set("enabled", g_enabled); d.set("profile", g_s.profile.c_str()); d.set("tweaks", a);
    if (!WriteFileAtomic(Path(), d.dump())) Log("autoswitch_save_failed");
}
void Load() {
    std::string text; Json d;
    if (!ReadFileText(Path(), text) || !Json::parse(text, d, 1u << 16)) return;
    g_enabled = d.getBool("enabled"); g_s.profile = d.getString("profile");
    if (const Json* a = d.find("tweaks")) for (size_t i = 0; i < a->size(); ++i) g_s.tweaks.push_back(a->at(i).asString());
}
// Process names only: no handle to the game is opened and nothing is injected.
std::vector<std::string> Running(bool& ok) {
    std::vector<std::string> out;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    ok = snap != INVALID_HANDLE_VALUE; if (!ok) return out;
    PROCESSENTRY32W e{}; e.dwSize = sizeof e;
    for (BOOL more = Process32FirstW(snap, &e); more; more = Process32NextW(snap, &e)) {
        const std::string p = GameProfileForExe(e.szExeFile);
        if (!p.empty() && std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
    }
    CloseHandle(snap); return out;
}
void DoApply(const std::string& id) {
    std::string err; const Json r = Profile_Apply(id, false, err);     // required members only: never HAGS
    std::vector<std::string> mine;
    if (const Json* a = r.find("results")) for (size_t i = 0; i < a->size(); ++i)
        if (a->at(i).getString("result") == "applied") mine.push_back(a->at(i).getString("tweak"));
    std::lock_guard<std::mutex> lk(g_mx);
    g_s = AutoSession{}; g_s.profile = id; g_s.tweaks = mine; g_busy = false; Save();
    Log("autoswitch_apply", id);
}
void DoRevert(const std::string& id, const std::vector<std::string>& tweaks) {
    std::string err; bool failed = false;
    if (!tweaks.empty()) { const Json r = Profile_Revert(id, err, &tweaks); failed = !err.empty() || r.getNumber("failed") > 0; }
    std::lock_guard<std::mutex> lk(g_mx);
    if (failed) g_s.blocked = true; else g_s = AutoSession{};
    g_busy = false; Save();
    Log(failed ? "autoswitch_revert_failed" : "autoswitch_revert", id);
}
void Poll(const SubmitJob& submit) {
    bool ok = false; const auto running = Running(ok); if (!ok) return;   // unknown is not "game closed"
    std::lock_guard<std::mutex> lk(g_mx);
    if (g_busy) return;
    const AutoAction act = Tick(g_s, g_enabled, running);
    if (act == AutoAction::Apply) { const std::string id = running.front(); g_busy = submit([id] { DoApply(id); }); }
    else if (act == AutoAction::Revert) { const std::string id = g_s.profile; const auto t = g_s.tweaks; g_busy = submit([id, t] { DoRevert(id, t); }); }
}
void Show(HWND h) { ShowWindow(h, SW_SHOW); ShowWindow(h, SW_RESTORE); SetForegroundWindow(h); }
void Menu(HWND h, const SubmitJob& submit) {
    bool on; { std::lock_guard<std::mutex> lk(g_mx); on = g_enabled; }
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, kOpen, L"เปิด / Open");
    AppendMenuW(m, MF_STRING | (on ? MF_CHECKED : 0), kAuto, L"สลับโปรไฟล์อัตโนมัติ / Auto profile");
    AppendMenuW(m, MF_STRING, kRevertAll, L"คืนค่าทั้งหมด / Revert all");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kExit, L"ออก / Exit");
    POINT p; GetCursorPos(&p); SetForegroundWindow(h);
    const UINT c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, h, nullptr);
    DestroyMenu(m);
    if (c == kOpen) Show(h);
    else if (c == kAuto) { std::lock_guard<std::mutex> lk(g_mx); g_enabled = !g_enabled; g_s.blocked = false; Save(); }
    else if (c == kRevertAll) {
        if (MessageBoxW(h, L"คืนค่าการปรับแต่งทั้งหมด?\nRevert all tweaks? Auto profile will be turned off.", L"BLACK//CORE", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
        { std::lock_guard<std::mutex> lk(g_mx); g_enabled = false; Save(); }   // otherwise a running game re-applies at once
        submit([] { Tweaks_RevertAll(); });
    }
    else if (c == kExit) PostMessageW(h, WM_CLOSE, 0, 0);
}
}

bool AutoSwitch_WakeHidden(const wchar_t* cls) {
    HWND h = FindWindowW(cls, nullptr);
    return h && !IsWindowVisible(h) && !IsElevated() && PostMessageW(h, WM_WAKE, 0, 0);
}
void AutoSwitch_Init(HWND h) {
    Load();
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g_icon.cbSize = sizeof g_icon; g_icon.hWnd = h; g_icon.uID = 1;
    g_icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP; g_icon.uCallbackMessage = WM_TRAY;
    g_icon.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
    lstrcpynW(g_icon.szTip, L"BLACK//CORE", 64);
    Shell_NotifyIconW(NIM_ADD, &g_icon);
    SetTimer(h, kTimer, 5000, nullptr);
}
bool AutoSwitch_Message(HWND h, UINT msg, WPARAM wp, LPARAM lp, const SubmitJob& submit, LRESULT& result) {
    result = 0;
    if (msg == WM_TIMER && wp == kTimer) { Poll(submit); return true; }
    if (msg == WM_TRAY) {
        if (lp == WM_LBUTTONUP) Show(h); else if (lp == WM_RBUTTONUP) Menu(h, submit);
        return true;
    }
    if (msg == WM_WAKE) { Show(h); return true; }
    if (g_taskbarCreated && msg == g_taskbarCreated) { Shell_NotifyIconW(NIM_ADD, &g_icon); return true; }   // Explorer restarted
    if (msg == WM_DESTROY) { KillTimer(h, kTimer); Shell_NotifyIconW(NIM_DELETE, &g_icon); }               // fall through to app
    return false;
}
} // namespace bc
