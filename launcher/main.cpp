// BLACK//CORE Launcher: small WebView2 window that checks for updates, downloads + verifies them, and launches the main app.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <wrl.h>
#if __has_include(<wrl/event.h>)
#include <wrl/event.h>
#endif
#include <WebView2.h>
#include <atomic>
#include <memory>
#include <new>
#include <new>
#include "../src/worker_executor.hpp"
#include <cctype>
#include "../src/util.hpp"
#include "../src/updater.hpp"
#include "../src/config.hpp"
#include "../src/sha256.hpp"
#include "../src/updatelogic.hpp"
#include "installer.hpp"

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
using namespace bc;

namespace {
constexpr wchar_t kHost[] = L"app.blackcore.local";
constexpr wchar_t kOrigin[] = L"https://app.blackcore.local/";
constexpr UINT WM_APP_RESULT = WM_APP + 1;

HWND g_hwnd = nullptr;
ComPtr<ICoreWebView2Controller> g_controller;
ComPtr<ICoreWebView2> g_webview;
std::atomic<bool> g_checkBusy{ false }, g_dlBusy{ false }, g_cancel{ false }, g_installBusy{ false };
std::atomic<bool> g_shuttingDown{ false };
WorkerExecutor g_workers(3);
bool g_recovered = false;   // an interrupted install was rolled back at start

bool StartsWith(const std::wstring& s, const wchar_t* p) { return s.rfind(p, 0) == 0; }
void PostToWeb(const Json& j) { if (g_webview) { const std::wstring w = Widen(j.dump()); g_webview->PostWebMessageAsJson(w.c_str()); } }
// from worker threads: marshal to the UI thread
void PostFromThread(const Json& j) {
    if (g_shuttingDown.load()) return;
    auto* s = new (std::nothrow) std::wstring(Widen(j.dump()));
    if (!s) return;
    if (g_shuttingDown.load() || !g_hwnd || !PostMessageW(g_hwnd, WM_APP_RESULT, 0, reinterpret_cast<LPARAM>(s))) delete s;
}
Json Reply(const std::string& id, bool ok, Json data, const std::string& err = "") {
    Json r = Json::object(); r.set("id", id); r.set("ok", ok);
    if (ok) r.set("data", std::move(data)); else r.set("error", err);
    return r;
}
bool ValidId(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    for (char c : id) if (!(isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_')) return false;
    return true;
}
std::wstring ExeDir() { wchar_t p[MAX_PATH]{}; GetModuleFileNameW(nullptr, p, MAX_PATH); std::wstring d(p); return d.substr(0, d.find_last_of(L"\\/")); }
void ResizeWebView() { if (g_controller && g_hwnd) { RECT r{}; GetClientRect(g_hwnd, &r); g_controller->put_Bounds(r); } }

void HandleMessage(const std::string& text) {
    Json req;
    if (!Json::parse(text, req, 8 * 1024) || !req.isObject()) { Log("launcher_bad_message", "parse"); return; }
    const std::string id = req.getString("id"), cmd = req.getString("cmd");
    if (!ValidId(id)) { Log("launcher_bad_message", "id"); return; }
    std::string err;
    auto finish = [&](Json data) { if (err.empty()) PostToWeb(Reply(id, true, std::move(data))); else PostToWeb(Reply(id, false, Json(), err)); };

    if (cmd == "getInfo") { Json i = Updater_Info(); i.set("recovered", g_recovered); finish(std::move(i)); }
    else if (cmd == "check") {
        bool expected = false;
        if (!g_checkBusy.compare_exchange_strong(expected, true)) { err = "BUSY"; finish(Json()); return; }
        if (!g_workers.Submit([id] {
            std::string e; Json d;
            try { d = Updater_Check(e); } catch (...) { e = "INTERNAL_ERROR"; }
            g_checkBusy = false;
            PostFromThread(e.empty() ? Reply(id, true, std::move(d)) : Reply(id, false, Json(), e));
        })) { g_checkBusy = false; err = "BUSY"; finish(Json()); }
    }
    else if (cmd == "download") {
        bool expected = false;
        if (!g_dlBusy.compare_exchange_strong(expected, true)) { err = "BUSY"; finish(Json()); return; }
        g_cancel = false; finish(Json::object());   // acknowledge; progress + result arrive as events
        if (!g_workers.Submit([] {
            std::string e; Json d;
            try {
                d = Updater_Download([](const DownloadProgress& p) {
                    Json ev = Json::object(); ev.set("event", "progress"); ev.set("bytes", static_cast<unsigned long long>(p.bytes));
                    ev.set("total", static_cast<unsigned long long>(p.total)); ev.set("speed", p.speed); PostFromThread(ev);
                }, g_cancel, e);
            } catch (...) { e = "INTERNAL_ERROR"; }
            Json ev = Json::object(); ev.set("event", "downloadDone"); ev.set("ok", e.empty());
            if (e.empty()) ev.set("result", d); else ev.set("error", e);
            g_dlBusy = false; PostFromThread(ev);
        })) { g_dlBusy = false; err = "BUSY"; finish(Json()); }
    }
    else if (cmd == "cancelDownload") { g_cancel = true; finish(Json::object()); }
    else if (cmd == "openUpdates") { ShellExecuteW(nullptr, L"open", SubDir(L"updates").c_str(), nullptr, nullptr, SW_SHOWNORMAL); finish(Json::object()); }
    else if (cmd == "install") {
        // No arguments are read from JavaScript: the package, version and hash come from the last verified download in this process.
        if (g_dlBusy || g_checkBusy) { err = "BUSY"; finish(Json()); return; }
        bool expected = false;
        if (!g_installBusy.compare_exchange_strong(expected, true)) { err = "BUSY"; finish(Json()); return; }
        finish(Json::object());   // acknowledge; stages + result arrive as events
        if (!g_workers.Submit([] {
            std::string e; Json d;
            try { d = Installer_Install([](const char* st) { Json ev = Json::object(); ev.set("event", "installStage"); ev.set("stage", st); PostFromThread(ev); }, e); }
            catch (...) { e = "INTERNAL_ERROR"; }
            Json ev = Json::object(); ev.set("event", "installDone"); ev.set("ok", e.empty());
            if (e.empty()) ev.set("result", d); else ev.set("error", e);
            g_installBusy = false; PostFromThread(ev);
        })) { g_installBusy = false; err = "BUSY"; finish(Json()); }
    }
    else if (cmd == "getHistory") { finish(Updater_History()); }
    else if (cmd == "skipVersion") { Json d = Updater_SkipCurrent(err); finish(std::move(d)); }
    else if (cmd == "clearSkip") { finish(Updater_ClearSkip()); }
    else if (cmd == "restartLauncher") {
        if (g_installBusy || g_dlBusy) { err = "BUSY"; finish(Json()); return; }
        wchar_t me[MAX_PATH]{}; GetModuleFileNameW(nullptr, me, MAX_PATH);
        if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", me, L"--restarted", ExeDir().c_str(), SW_SHOWNORMAL)) <= 32) { err = "LAUNCH_FAILED"; finish(Json()); return; }
        finish(Json::object()); PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    }
    else if (cmd == "launchApp") {
        const std::wstring dir = ExeDir(), exe = dir + L"\\BLACK_CORE.exe";
        if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) { err = "APP_NOT_FOUND"; finish(Json()); return; }
        if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL)) <= 32) { err = "LAUNCH_FAILED"; finish(Json()); return; }
        Log("launcher_launched_app"); finish(Json::object()); PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    }
    else { Log("launcher_unknown_cmd", cmd); err = "UNKNOWN_COMMAND"; finish(Json()); }
}

void FailWebView(const wchar_t* t) { MessageBoxW(g_hwnd, t, L"BLACK//CORE Launcher", MB_OK | MB_ICONERROR); }

void InitWebView() {
    const std::wstring userData = SubDir(L"WebView2-Launcher");
    CreateCoreWebView2EnvironmentWithOptions(nullptr, userData.c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [](HRESULT result, ICoreWebView2Environment* env) -> HRESULT {
                if (FAILED(result) || !env) { FailWebView(L"Microsoft Edge WebView2 Runtime is required.\nInstall it from: https://go.microsoft.com/fwlink/p/?LinkId=2124703"); return result; }
                env->CreateCoreWebView2Controller(g_hwnd, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                    [](HRESULT hr, ICoreWebView2Controller* controller) -> HRESULT {
                        if (FAILED(hr) || !controller) { FailWebView(L"Could not create the WebView2 controller."); return hr; }
                        g_controller = controller; g_controller->get_CoreWebView2(&g_webview); ResizeWebView();
                        ComPtr<ICoreWebView2Controller2> c2;
                        if (SUCCEEDED(g_controller.As(&c2)) && c2) { COREWEBVIEW2_COLOR bg{ 255, 8, 8, 8 }; c2->put_DefaultBackgroundColor(bg); }
                        ComPtr<ICoreWebView2Settings> st; g_webview->get_Settings(&st);
                        if (st) {
                            st->put_IsStatusBarEnabled(FALSE); st->put_AreDefaultContextMenusEnabled(FALSE); st->put_IsZoomControlEnabled(FALSE);
#ifdef NDEBUG
                            st->put_AreDevToolsEnabled(FALSE);
#endif
                            ComPtr<ICoreWebView2Settings3> st3; if (SUCCEEDED(st.As(&st3)) && st3) st3->put_AreBrowserAcceleratorKeysEnabled(FALSE);
                        }
                        EventRegistrationToken t1{}, t2{}, t3{};
                        g_webview->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
                            [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* a) -> HRESULT {
                                LPWSTR uri = nullptr; a->get_Uri(&uri); std::wstring u = uri ? uri : L""; CoTaskMemFree(uri);
                                if (!StartsWith(u, kOrigin)) { a->put_Cancel(TRUE); Log("launcher_blocked_navigation", Narrow(u)); }
                                return S_OK; }).Get(), &t1);
                        g_webview->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                            [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) -> HRESULT { a->put_Handled(TRUE); return S_OK; }).Get(), &t2);
                        g_webview->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                            [](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) -> HRESULT {
                                LPWSTR src = nullptr; a->get_Source(&src); std::wstring source = src ? src : L""; CoTaskMemFree(src);
                                if (!StartsWith(source, kOrigin)) { Log("launcher_blocked_origin", Narrow(source)); return S_OK; }
                                LPWSTR msg = nullptr; if (FAILED(a->TryGetWebMessageAsString(&msg)) || !msg) return S_OK;
                                std::string text = Narrow(msg); CoTaskMemFree(msg); HandleMessage(text); return S_OK; }).Get(), &t3);
                        ComPtr<ICoreWebView2_3> wv3;
                        if (FAILED(g_webview.As(&wv3)) || !wv3) { FailWebView(L"WebView2 Runtime is too old. Please update Microsoft Edge WebView2."); return E_FAIL; }
                        wv3->SetVirtualHostNameToFolderMapping(kHost, (ExeDir() + L"\\web").c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY_CORS);
                        g_webview->Navigate((std::wstring(kOrigin) + L"launcher.html").c_str());
                        return S_OK; }).Get());
                return S_OK; }).Get());
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_SIZE: ResizeWebView(); return 0;
    case WM_APP_RESULT: { std::unique_ptr<std::wstring> s(reinterpret_cast<std::wstring*>(lParam)); if (g_webview && s) g_webview->PostWebMessageAsJson(s->c_str()); return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_CLOSE: {
        if (!g_shuttingDown.exchange(true)) {
            g_cancel = true; // allow an active download to stop before shutdown completes
            g_workers.Shutdown(); // installer is deliberately allowed to finish its atomic install/rollback
            MSG pending{};
            while (PeekMessageW(&pending, hwnd, WM_APP_RESULT, WM_APP_RESULT, PM_REMOVE))
                delete reinterpret_cast<std::wstring*>(pending.lParam);
        }
        DestroyWindow(hwnd);
        return 0;
    }
    case WM_DESTROY: g_hwnd = nullptr; PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}
} // namespace

// "BLACK_CORE_Launcher.exe --selftest": verifies the Windows CNG SHA-256 path against known vectors and shows PASS/FAIL.
static int RunSelfTest() {
    struct V { const char* in; size_t rep; const char* hex; } vs[] = {
        { "", 1, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" },
        { "abc", 1, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" },
        { "a", 1000000, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0" } };
    std::wstring report; bool all = true;
    for (const auto& v : vs) {
        Sha256 h; std::string out; bool ok = h.ok();
        if (ok) { const std::string in = v.in; for (size_t i = 0; i < v.rep; ++i) h.Update(in.data(), in.size()); ok = h.Final(out) && out == v.hex; }
        report += std::wstring(ok ? L"PASS  " : L"FAIL  ") + L"SHA-256 vector (" + std::to_wstring(v.rep) + L"x '" + Widen(v.in) + L"')\n"; all &= ok;
    }
    Version a, b; bool lv = ParseVersion("v0.3.1", a) && ParseVersion(BC_APP_VERSION, b);
    report += std::wstring(lv ? L"PASS  " : L"FAIL  ") + L"Version parser (current " + Widen(BC_APP_VERSION) + L")\n"; all &= lv;
    Log(all ? "selftest_pass" : "selftest_fail");
    MessageBoxW(nullptr, report.c_str(), all ? L"BLACK//CORE self-test: PASS" : L"BLACK//CORE self-test: FAIL", MB_OK | (all ? MB_ICONINFORMATION : MB_ICONERROR));
    return all ? 0 : 1;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR cmdLine, int show) {
    if (cmdLine && wcsstr(cmdLine, L"--selftest")) return RunSelfTest();
    // one launcher at a time
    const bool restarted = cmdLine && wcsstr(cmdLine, L"--restarted");
    HANDLE mtx = CreateMutexW(nullptr, TRUE, L"Local\\BLACK_CORE_LAUNCHER");
    for (int i = 0; restarted && GetLastError() == ERROR_ALREADY_EXISTS && i < 25; ++i) {   // previous launcher is still closing
        if (mtx) CloseHandle(mtx); Sleep(200); mtx = CreateMutexW(nullptr, TRUE, L"Local\\BLACK_CORE_LAUNCHER");
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Log("launcher_start", BC_APP_VERSION);
    g_recovered = Installer_Recover();   // roll back an interrupted install, delete leftover .bcold files

    WNDCLASSEXW wc{}; wc.cbSize = sizeof wc;
    wc.lpfnWndProc = WndProc; wc.hInstance = instance; wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(8, 8, 8)); wc.lpszClassName = L"BLACK_CORE_LAUNCHER_WINDOW"; wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    RegisterClassExW(&wc);

    const UINT dpi = GetDpiForSystem(); const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT rc{ 0, 0, MulDiv(560, dpi, 96), MulDiv(820, dpi, 96) }; AdjustWindowRectExForDpi(&rc, style, FALSE, 0, dpi);
    const int w = rc.right - rc.left, h = rc.bottom - rc.top;
    g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"BLACK//CORE Launcher", style, (GetSystemMetrics(SM_CXSCREEN) - w) / 2, (GetSystemMetrics(SM_CYSCREEN) - h) / 2, w, h, nullptr, nullptr, instance, nullptr);
    if (!g_hwnd) return 1;
    const BOOL dark = TRUE; DwmSetWindowAttribute(g_hwnd, 20, &dark, sizeof dark);
    const COLORREF cap = RGB(8, 8, 8); DwmSetWindowAttribute(g_hwnd, 35, &cap, sizeof cap);
    ShowWindow(g_hwnd, show); UpdateWindow(g_hwnd);
    InitWebView();

    MSG m{};
    while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    g_controller.Reset(); g_webview.Reset();
    Log("launcher_exit"); CoUninitialize(); if (mtx) CloseHandle(mtx);
    return static_cast<int>(m.wParam);
}
