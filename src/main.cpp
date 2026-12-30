// BLACK//CORE host: Win32 window + WebView2. All privileged work lives behind an allowlisted JSON command bridge.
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
#include <thread>
#include <memory>
#include <new>
#include <functional>
#include "worker_executor.hpp"
#include <cctype>
#include "util.hpp"
#include "telemetry.hpp"
#include "tweaks.hpp"
#include "diagnostics.hpp"
#include "network.hpp"
#include "bench.hpp"
#include "config.hpp"
#include "bridge.hpp"
#include "autoswitch.hpp"
#include "extras.hpp"
#include "cleaner.hpp"
#include "netlog.hpp"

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
std::atomic<bool> g_pingBusy{ false };
std::atomic<bool> g_dnsBusy{ false };
std::atomic<bool> g_netMonitorBusy{ false };
std::atomic<bool> g_cpuBenchBusy{ false };
std::atomic<bool> g_netBenchBusy{ false };
std::atomic<bool> g_shuttingDown{ false };
WorkerExecutor g_commandWorkers(1); // serialize native bridge operations, especially registry transactions
WorkerExecutor g_backgroundWorkers(2); // independent read-only network work

bool StartsWith(const std::wstring& s, const wchar_t* prefix) { return s.rfind(prefix, 0) == 0; }

void PostToWeb(const Json& j) {
    if (!g_webview) return;
    const std::wstring w = Widen(j.dump());
    g_webview->PostWebMessageAsJson(w.c_str());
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

bool PostWorkerReply(const std::string& id, bool ok, Json data, const std::string& err = "") {
    if (g_shuttingDown.load()) return false;
    auto* message = new (std::nothrow) std::wstring(Widen(Reply(id, ok, std::move(data), err).dump()));
    if (!message) return false;
    if (g_shuttingDown.load() || !g_hwnd || !PostMessageW(g_hwnd, WM_APP_RESULT, 0, reinterpret_cast<LPARAM>(message))) {
        delete message;
        return false;
    }
    return true;
}

template <typename Work>
bool SubmitBridgeCommand(const std::string& id, Work work) {
    return g_commandWorkers.Submit([id, work = std::move(work)]() mutable {
        std::string error;
        Json data;
        try { data = work(error); }
        catch (...) { error = "INTERNAL_ERROR"; }
        PostWorkerReply(id, error.empty(), std::move(data), error);
    });
}

void ResizeWebView() {
    if (!g_controller || !g_hwnd) return;
    RECT r{}; GetClientRect(g_hwnd, &r); g_controller->put_Bounds(r);
}

// ---------- command bridge (allowlist) ----------
void HandleMessage(const std::string& text) {
    Json req;
    if (!Json::parse(text, req, 16 * 1024) || !req.isObject()) { Log("bad_message", "parse"); return; }
    const std::string id = req.getString("id"), cmd = req.getString("cmd");
    if (!ValidId(id)) { Log("bad_message", "id"); return; }
    const Json* argsP = req.find("args");
    const Json args = (argsP && argsP->isObject()) ? *argsP : Json::object();
    std::string err;

    auto finish = [&](Json data) { if (err.empty()) PostToWeb(Reply(id, true, std::move(data))); else PostToWeb(Reply(id, false, Json(), err)); };

    if (cmd == "getAppInfo") { Json d = Json::object(); d.set("version", BC_APP_VERSION); finish(std::move(d)); }
    else if (cmd == "getTelemetry") { finish(Telemetry_Snapshot()); }
    else if (cmd == "getTweaks") { finish(Tweaks_List()); }
    else if (cmd == "getHistory") { finish(Tweaks_History()); }
    else if (cmd == "getDiagnostics") { if (!SubmitBridgeCommand(id, [](std::string&) { return Diagnostics_All(); })) { err = "BUSY"; finish(Json()); } }
    else if (cmd == "exportBackup") { if (!SubmitBridgeCommand(id, [](std::string& e) { return Tweaks_ExportBackup(e); })) { err = "BUSY"; finish(Json()); } }
    else if (cmd == "openExports") { ShellExecuteW(nullptr, L"open", SubDir(L"exports").c_str(), nullptr, nullptr, SW_SHOWNORMAL); finish(Json::object()); }
    else if (cmd == "previewTweak") { if (!SubmitBridgeCommand(id, [args](std::string& e) { return Tweaks_Preview(args.getString("tweak"), e); })) { err = "BUSY"; finish(Json()); } }
    else if (cmd == "applyTweak") { if (!SubmitBridgeCommand(id, [args](std::string& e) { return Tweaks_Apply(args.getString("tweak"), e); })) { err = "BUSY"; finish(Json()); } }
    else if (cmd == "revertTweak") { if (!SubmitBridgeCommand(id, [args](std::string& e) { return Tweaks_Revert(args.getString("tweak"), e); })) { err = "BUSY"; finish(Json()); } }
    else if (cmd == "revertAll") { if (!SubmitBridgeCommand(id, [](std::string&) { return Tweaks_RevertAll(); })) { err = "BUSY"; finish(Json()); } }
    else if (cmd == "recover") { if (!SubmitBridgeCommand(id, [](std::string&) { Json d = Json::object(); d.set("unresolved", Tweaks_RecoverPending()); return d; })) { err = "BUSY"; finish(Json()); } }
    else if (cmd == "openLogs") {
        ShellExecuteW(nullptr, L"open", SubDir(L"logs").c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        finish(Json::object());
    }
    else if (cmd == "relaunchAdmin") {
        if (IsElevated()) { err = "ALREADY_ELEVATED"; finish(Json()); return; }
        wchar_t exe[MAX_PATH]{}; GetModuleFileNameW(nullptr, exe, MAX_PATH);
        SHELLEXECUTEINFOW sei{}; sei.cbSize = sizeof sei; sei.lpVerb = L"runas"; sei.lpFile = exe; sei.nShow = SW_SHOWNORMAL;
        if (ShellExecuteExW(&sei)) { finish(Json::object()); PostMessageW(g_hwnd, WM_CLOSE, 0, 0); }
        else { err = "ELEVATION_CANCELLED"; finish(Json()); }
    }
    else if (cmd == "ping") {
        int preset = static_cast<int>(args.getNumber("target", 0));
        if (preset < 0 || preset > 2) { err = "BAD_ARGS"; finish(Json()); return; }
        bool expected = false;
        if (!g_pingBusy.compare_exchange_strong(expected, true)) { err = "BUSY"; finish(Json()); return; }
        if (!g_backgroundWorkers.Submit([id, preset] {
            Json d; try { d = Ping_Run(preset); } catch (...) { g_pingBusy = false; PostWorkerReply(id, false, Json(), "INTERNAL_ERROR"); return; }
            g_pingBusy = false; PostWorkerReply(id, true, std::move(d));
        })) { g_pingBusy = false; err = "BUSY"; finish(Json()); }
    }
    else if (cmd == "networkMonitor") {
        bool expected = false;
        if (!g_netMonitorBusy.compare_exchange_strong(expected, true)) { err = "BUSY"; finish(Json()); return; }
        if (!g_backgroundWorkers.Submit([id] {
            Json d; try { d = Net_MonitorSnapshot(); } catch (...) { g_netMonitorBusy = false; PostWorkerReply(id, false, Json(), "INTERNAL_ERROR"); return; }
            g_netMonitorBusy = false; PostWorkerReply(id, true, std::move(d));
        })) { g_netMonitorBusy = false; err = "BUSY"; finish(Json()); }
    }
    else if (cmd == "benchCpuRun") {
        const unsigned seconds = static_cast<unsigned>(args.getNumber("seconds", 3));
        bool expected = false;
        if (!g_cpuBenchBusy.compare_exchange_strong(expected, true)) { err = "BUSY"; finish(Json()); return; }
        if (!g_backgroundWorkers.Submit([id, seconds] {
            std::string e; Json d; try { d = Bench_CpuRun(seconds, e); } catch (...) { e = "INTERNAL_ERROR"; }
            g_cpuBenchBusy = false; PostWorkerReply(id, e.empty(), std::move(d), e);
        })) { g_cpuBenchBusy = false; err = "BUSY"; finish(Json()); }
    }
    else if (cmd == "benchRecord") {             // ~70 s: background worker
        static std::atomic<bool> busy{ false };
        bool expected = false;
        if (!busy.compare_exchange_strong(expected, true)) { err = "BUSY"; finish(Json()); return; }
        if (!g_backgroundWorkers.Submit([id] {
            std::string e; Json d; try { d = Bench_Record(g_shuttingDown, e); } catch (...) { e = "INTERNAL_ERROR"; }
            busy = false; PostWorkerReply(id, e.empty(), std::move(d), e);
        })) { busy = false; err = "BUSY"; finish(Json()); }
    }
    else if (cmd == "cleanScan" || cmd == "cleanRun") {   // file walking: background worker
        static std::atomic<bool> busy{ false };
        bool expected = false;
        if (!busy.compare_exchange_strong(expected, true)) { err = "BUSY"; finish(Json()); return; }
        const std::string ids = args.getString("ids"); const bool remove = cmd == "cleanRun";
        if (!g_backgroundWorkers.Submit([id, ids, remove] {
            std::string e; Json d; try { d = Cleaner_Run(ids, remove, g_shuttingDown); } catch (...) { e = "INTERNAL_ERROR"; }
            busy = false; PostWorkerReply(id, e.empty(), std::move(d), e);
        })) { busy = false; err = "BUSY"; finish(Json()); }
    }
    else if (cmd.rfind("x", 0) == 0) {           // extras: may be slow, background worker
        if (!g_backgroundWorkers.Submit([id, cmd, args] {
            std::string e; Json d; try { d = Extras_Run(cmd, args, g_shuttingDown, e); } catch (...) { e = "INTERNAL_ERROR"; }
            PostWorkerReply(id, e.empty(), std::move(d), e);
        })) { err = "BUSY"; finish(Json()); }
    }
    else if (cmd == "benchNetworkObserve") {
        const unsigned seconds = static_cast<unsigned>(args.getNumber("seconds", 10));
        bool expected = false;
        if (!g_netBenchBusy.compare_exchange_strong(expected, true)) { err = "BUSY"; finish(Json()); return; }
        if (!g_backgroundWorkers.Submit([id, seconds] {
            std::string e; Json d; try { d = Net_ThroughputObserve(seconds, e); } catch (...) { e = "INTERNAL_ERROR"; }
            g_netBenchBusy = false; PostWorkerReply(id, e.empty(), std::move(d), e);
        })) { g_netBenchBusy = false; err = "BUSY"; finish(Json()); }
    }
    else if (cmd == "dnsBenchmark") {          // ~10-20 s of network I/O: worker thread, result posted back like "ping"
        bool expected = false;
        if (!g_dnsBusy.compare_exchange_strong(expected, true)) { err = "BUSY"; finish(Json()); return; }
        if (!g_backgroundWorkers.Submit([id] {
            Json d; try { d = Net_DnsBenchmark(); } catch (...) { g_dnsBusy = false; PostWorkerReply(id, false, Json(), "INTERNAL_ERROR"); return; }
            g_dnsBusy = false; PostWorkerReply(id, true, std::move(d));
        })) { g_dnsBusy = false; err = "BUSY"; finish(Json()); }
    }
    else {
        const bool queued = SubmitBridgeCommand(id, [cmd, args](std::string& e) {
            Json d; bool handled = false;
            Bridge_Sync(cmd, args, d, e, handled);
            if (!handled) e = "UNKNOWN_COMMAND";
            return d;
        });
        if (!queued) { err = "BUSY"; finish(Json()); }
    }
}

// ---------- WebView2 ----------
void FailWebView(const wchar_t* text) {
    MessageBoxW(g_hwnd, text, L"BLACK//CORE", MB_OK | MB_ICONERROR);
}

void InitWebView() {
    const std::wstring userData = SubDir(L"WebView2");
    CreateCoreWebView2EnvironmentWithOptions(nullptr, userData.c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [](HRESULT result, ICoreWebView2Environment* env) -> HRESULT {
                if (FAILED(result) || !env) {
                    FailWebView(L"Microsoft Edge WebView2 Runtime is required.\nInstall it from: https://go.microsoft.com/fwlink/p/?LinkId=2124703");
                    return result;
                }
                env->CreateCoreWebView2Controller(g_hwnd,
                    Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                        [](HRESULT hr, ICoreWebView2Controller* controller) -> HRESULT {
                            if (FAILED(hr) || !controller) { FailWebView(L"Could not create the WebView2 controller."); return hr; }
                            g_controller = controller;
                            g_controller->get_CoreWebView2(&g_webview);
                            ResizeWebView();

                            ComPtr<ICoreWebView2Controller2> c2;
                            if (SUCCEEDED(g_controller.As(&c2)) && c2) { COREWEBVIEW2_COLOR bg{ 255, 8, 8, 8 }; c2->put_DefaultBackgroundColor(bg); }

                            ComPtr<ICoreWebView2Settings> st;
                            g_webview->get_Settings(&st);
                            if (st) {
                                st->put_IsStatusBarEnabled(FALSE);
                                st->put_AreDefaultContextMenusEnabled(FALSE);
                                st->put_IsZoomControlEnabled(FALSE);
#ifdef NDEBUG
                                st->put_AreDevToolsEnabled(FALSE);
#endif
                                ComPtr<ICoreWebView2Settings3> st3;
                                if (SUCCEEDED(st.As(&st3)) && st3) st3->put_AreBrowserAcceleratorKeysEnabled(FALSE);
                            }

                            // Only our own virtual origin may be shown; everything else is cancelled.
                            EventRegistrationToken t1{}, t2{}, t3{};
                            g_webview->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
                                [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* a) -> HRESULT {
                                    LPWSTR uri = nullptr; a->get_Uri(&uri);
                                    std::wstring u = uri ? uri : L""; CoTaskMemFree(uri);
                                    if (!StartsWith(u, kOrigin)) { a->put_Cancel(TRUE); Log("blocked_navigation", Narrow(u)); }
                                    return S_OK;
                                }).Get(), &t1);
                            g_webview->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                                [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) -> HRESULT { a->put_Handled(TRUE); return S_OK; }).Get(), &t2);
                            g_webview->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                                [](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) -> HRESULT {
                                    LPWSTR src = nullptr; a->get_Source(&src);
                                    std::wstring source = src ? src : L""; CoTaskMemFree(src);
                                    if (!StartsWith(source, kOrigin)) { Log("blocked_origin", Narrow(source)); return S_OK; }
                                    LPWSTR msg = nullptr;
                                    if (FAILED(a->TryGetWebMessageAsString(&msg)) || !msg) return S_OK;
                                    std::string text = Narrow(msg); CoTaskMemFree(msg);
                                    HandleMessage(text);
                                    return S_OK;
                                }).Get(), &t3);

                            wchar_t path[MAX_PATH]{}; GetModuleFileNameW(nullptr, path, MAX_PATH);
                            std::wstring dir(path); dir = dir.substr(0, dir.find_last_of(L"\\/"));
                            ComPtr<ICoreWebView2_3> wv3;
                            if (FAILED(g_webview.As(&wv3)) || !wv3) { FailWebView(L"WebView2 Runtime is too old. Please update Microsoft Edge WebView2."); return E_FAIL; }
                            wv3->SetVirtualHostNameToFolderMapping(kHost, (dir + L"\\web").c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY_CORS);
                            g_webview->Navigate((std::wstring(kOrigin) + L"index.html").c_str());
                            return S_OK;
                        }).Get());
                return S_OK;
            }).Get());
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    LRESULT handled = 0;
    if (AutoSwitch_Message(hwnd, msg, wParam, lParam, [](std::function<void()> job) { return g_commandWorkers.Submit(std::move(job)); }, handled)) return handled;
    switch (msg) {
    case WM_SIZE:
        if (g_controller) g_controller->put_IsVisible(wParam != SIZE_MINIMIZED);
        if (wParam == SIZE_MINIMIZED) ShowWindow(hwnd, SW_HIDE);   // minimise = go to tray; close still exits
        else ResizeWebView();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mm = reinterpret_cast<MINMAXINFO*>(lParam);
        const UINT dpi = GetDpiForWindow(hwnd);
        mm->ptMinTrackSize.x = MulDiv(1024, dpi, 96); mm->ptMinTrackSize.y = MulDiv(640, dpi, 96);
        return 0;
    }
    case WM_APP_RESULT: {
        std::unique_ptr<std::wstring> s(reinterpret_cast<std::wstring*>(lParam));
        if (g_webview && s) g_webview->PostWebMessageAsJson(s->c_str());
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_CLOSE: {
        if (!g_shuttingDown.exchange(true)) {
            g_commandWorkers.Shutdown();
            g_backgroundWorkers.Shutdown();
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

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Log("start", IsElevated() ? "elevated" : "standard");
    if (AutoSwitch_WakeHidden(L"BLACK_CORE_WINDOW")) { CoUninitialize(); return 0; }
    Tweaks_RecoverPending();     // roll back any transaction a crash left half-applied
    Telemetry_Init();

    WNDCLASSEXW wc{ sizeof wc };
    wc.lpfnWndProc = WndProc; wc.hInstance = instance; wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(8, 8, 8)); wc.lpszClassName = L"BLACK_CORE_WINDOW";
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    RegisterClassExW(&wc);

    g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"BLACK//CORE", WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 1440, 900, nullptr, nullptr, instance, nullptr);
    if (!g_hwnd) return 1;
    const BOOL dark = TRUE; DwmSetWindowAttribute(g_hwnd, 20 /*USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof dark);
    const COLORREF cap = RGB(8, 8, 8); DwmSetWindowAttribute(g_hwnd, 35 /*CAPTION_COLOR*/, &cap, sizeof cap);

    ShowWindow(g_hwnd, show); UpdateWindow(g_hwnd);
    InitWebView();
    AutoSwitch_Init(g_hwnd);
    NetLog_Start();

    MSG m{};
    while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    NetLog_Stop();
    g_controller.Reset(); g_webview.Reset();
    Log("exit");
    CoUninitialize();
    return static_cast<int>(m.wParam);
}
