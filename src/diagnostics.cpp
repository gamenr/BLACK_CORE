// Read-only diagnostics for the Diagnostics page. Every function only QUERIES Windows.
#include "diagnostics.hpp"
#include <dxgi.h>
#include <powrprof.h>
#include <winsvc.h>
#include <vector>
#include <set>
#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <string>

namespace bc {
namespace {

// ---- registry readers (64-bit view, read-only) ----
bool RegDw(HKEY root, const wchar_t* path, const wchar_t* name, DWORD& out) {
    DWORD sz = sizeof out, type = 0;
    return RegGetValueW(root, path, name, RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, &type, &out, &sz) == ERROR_SUCCESS;
}
bool RegStr(HKEY root, const wchar_t* path, const wchar_t* name, std::wstring& out) {
    DWORD sz = 0;
    if (RegGetValueW(root, path, name, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, nullptr, &sz) != ERROR_SUCCESS || sz < sizeof(wchar_t)) return false;
    std::wstring b(sz / sizeof(wchar_t), L'\0');
    if (RegGetValueW(root, path, name, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, b.data(), &sz) != ERROR_SUCCESS) return false;
    while (!b.empty() && b.back() == L'\0') b.pop_back();
    out = b; return true;
}
// -1 when the value does not exist (so the UI can show "Windows default")
int DwOr(HKEY root, const wchar_t* path, const wchar_t* name) { DWORD v = 0; return RegDw(root, path, name, v) ? static_cast<int>(v) : -1; }

// ---- power-setting GUIDs (documented in winnt.h / powrprof docs) ----
constexpr GUID kSubProcessor = { 0x54533251, 0x82be, 0x4824, { 0x96, 0xc1, 0x47, 0xb6, 0x0b, 0x74, 0x0d, 0x00 } };
constexpr GUID kBoostMode    = { 0xbe337238, 0x0d82, 0x4146, { 0xa9, 0x60, 0x4f, 0x37, 0x49, 0xd4, 0x70, 0xc7 } };
constexpr GUID kProcMin      = { 0x893dee8e, 0x2bef, 0x41e0, { 0x89, 0xc6, 0xb5, 0x5d, 0x09, 0x29, 0x96, 0x4c } };
constexpr GUID kProcMax      = { 0xbc5038f7, 0x23e0, 0x4960, { 0x96, 0xda, 0x33, 0xab, 0xaf, 0x59, 0x35, 0xec } };
constexpr GUID kSubPcie      = { 0x501a4d13, 0x42af, 0x4429, { 0x9f, 0xd1, 0xa8, 0x21, 0x8c, 0x26, 0x8e, 0x20 } };
constexpr GUID kAspm         = { 0xee12f906, 0xd277, 0x404b, { 0xb6, 0xda, 0xe5, 0xfa, 0x1a, 0x57, 0x6d, 0xf5 } };

// Output record of CallNtPowerInformation(ProcessorInformation). Declared here because not every Windows SDK
// exposes the SDK's own struct; layout is the documented one (6 x ULONG per logical processor).
struct CpuPowerInfo { ULONG Number, MaxMhz, CurrentMhz, MhzLimit, MaxIdleState, CurrentIdleState; };
static_assert(sizeof(CpuPowerInfo) == 24, "unexpected CpuPowerInfo layout");

struct PowerPlan { GUID guid{}; bool ok = false; std::string name; };
PowerPlan ActivePlan() {
    PowerPlan p; GUID* g = nullptr;
    if (PowerGetActiveScheme(nullptr, &g) == ERROR_SUCCESS && g) {
        p.guid = *g; p.ok = true;
        wchar_t buf[256]{}; DWORD sz = sizeof buf;
        if (PowerReadFriendlyName(nullptr, g, nullptr, nullptr, reinterpret_cast<PUCHAR>(buf), &sz) == ERROR_SUCCESS && buf[0]) p.name = Narrow(buf);
        LocalFree(g);
    }
    return p;
}
// AC/DC index of one power setting; -1 when unavailable on this system/plan.
Json PowerPair(const PowerPlan& pl, const GUID& sub, const GUID& setting) {
    Json o = Json::object(); long long ac = -1, dc = -1;
    if (pl.ok) {
        DWORD v = 0;
        if (PowerReadACValueIndex(nullptr, &pl.guid, &sub, &setting, &v) == ERROR_SUCCESS) ac = v;
        if (PowerReadDCValueIndex(nullptr, &pl.guid, &sub, &setting, &v) == ERROR_SUCCESS) dc = v;
    }
    o.set("ac", ac); o.set("dc", dc); return o;
}

std::string VendorName(UINT id) {
    switch (id) { case 0x10DE: return "NVIDIA"; case 0x1002: case 0x1022: return "AMD"; case 0x8086: return "Intel"; case 0x1414: return "Microsoft"; default: return "Unknown"; }
}

} // namespace

// ================= compatibility =================
Json Diag_Compat() {
    Json o = Json::object();
    typedef LONG (WINAPI* RtlGetVersionFn)(OSVERSIONINFOW*);
    OSVERSIONINFOW vi{}; vi.dwOSVersionInfoSize = sizeof vi; bool have = false;
    if (HMODULE nt = GetModuleHandleW(L"ntdll.dll"))
        if (auto fn = reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(GetProcAddress(nt, "RtlGetVersion")))) have = fn(&vi) == 0;
    const wchar_t* cv = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    std::wstring disp, edition, product;
    RegStr(HKEY_LOCAL_MACHINE, cv, L"DisplayVersion", disp);
    RegStr(HKEY_LOCAL_MACHINE, cv, L"EditionID", edition);
    RegStr(HKEY_LOCAL_MACHINE, cv, L"ProductName", product);
    const int ubr = DwOr(HKEY_LOCAL_MACHINE, cv, L"UBR");
    const unsigned build = have ? static_cast<unsigned>(vi.dwBuildNumber) : 0u;
    o.set("detected", have);
    o.set("major", have ? static_cast<int>(vi.dwMajorVersion) : 0); o.set("build", static_cast<int>(build)); o.set("ubr", ubr);
    o.set("displayVersion", Narrow(disp)); o.set("edition", Narrow(edition)); o.set("product", Narrow(product));
    // Windows 11 reports ProductName "Windows 10" on many builds, so decide by build number.
    o.set("family", build >= 22000 ? "Windows 11" : (build >= 10240 ? "Windows 10" : "Unsupported"));
    o.set("supportedOs", build >= 19041);                 // app targets Windows 10 2004+ / Windows 11
    o.set("hagsOsSupported", build >= 19041);             // HAGS arrived in Windows 10 2004
    SYSTEM_INFO si{}; GetNativeSystemInfo(&si);
    o.set("arch", si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ? "x64" : (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64 ? "arm64" : "other"));
    o.set("elevated", IsElevated());
    return o;
}

// ================= CPU =================
Json Diag_Cpu() {
    Json o = Json::object();
    std::wstring name; const wchar_t* cp = L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0";
    RegStr(HKEY_LOCAL_MACHINE, cp, L"ProcessorNameString", name);
    o.set("name", Narrow(name)); o.set("ratedMhz", DwOr(HKEY_LOCAL_MACHINE, cp, L"~MHz"));
    const unsigned logical = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    o.set("logical", logical); o.set("groups", static_cast<unsigned>(GetActiveProcessorGroupCount()));

    // CPU Sets (what the Windows scheduler actually sees: cores, efficiency classes, parked state)
    Json sets = Json::object();
    ULONG len = 0; GetSystemCpuSetInformation(nullptr, 0, &len, GetCurrentProcess(), 0);
    if (len) {
        std::vector<BYTE> buf(len);
        if (GetSystemCpuSetInformation(reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buf.data()), len, &len, GetCurrentProcess(), 0)) {
            unsigned count = 0, parked = 0; std::set<int> eff, cores;
            for (ULONG off = 0; off < len;) {
                auto* e = reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buf.data() + off);
                if (e->Size == 0) break;
                if (e->Type == CpuSetInformation) {
                    ++count; eff.insert(e->CpuSet.EfficiencyClass); cores.insert(static_cast<int>(e->CpuSet.Group) * 4096 + e->CpuSet.CoreIndex);
                    if (e->CpuSet.Parked) ++parked;
                }
                off += e->Size;
            }
            sets.set("count", count); sets.set("cores", static_cast<unsigned>(cores.size())); sets.set("parked", parked);
            sets.set("efficiencyClasses", static_cast<unsigned>(eff.size()));
            sets.set("hybrid", eff.size() > 1);   // P-core / E-core style layout
        }
    }
    o.set("cpuSets", sets);

    // Current/max clock per logical processor (summarised)
    Json clk = Json::object();
    if (logical > 0 && logical <= 1024) {
        std::vector<CpuPowerInfo> ppi(logical);
        if (CallNtPowerInformation(ProcessorInformation, nullptr, 0, ppi.data(), static_cast<ULONG>(ppi.size() * sizeof(ppi[0]))) == 0) {
            unsigned long long sum = 0; unsigned mx = 0, lim = 0xFFFFFFFFu, hi = 0;
            for (const auto& p : ppi) { sum += p.CurrentMhz; mx = std::max<unsigned>(mx, p.MaxMhz); lim = std::min<unsigned>(lim, p.MhzLimit); hi = std::max<unsigned>(hi, p.CurrentMhz); }
            clk.set("avgMhz", static_cast<unsigned>(sum / ppi.size())); clk.set("peakMhz", hi); clk.set("maxMhz", mx); clk.set("limitMhz", lim == 0xFFFFFFFFu ? 0u : lim);
        }
    }
    o.set("clock", clk);

    // Power settings of the ACTIVE plan (read-only)
    PowerPlan pl = ActivePlan();
    Json pw = Json::object(); pw.set("plan", pl.name);
    pw.set("boostMode", PowerPair(pl, kSubProcessor, kBoostMode));   // 0 disabled, 1 enabled, 2 aggressive, 3.. efficient variants
    pw.set("minState", PowerPair(pl, kSubProcessor, kProcMin));       // percent
    pw.set("maxState", PowerPair(pl, kSubProcessor, kProcMax));       // percent
    o.set("power", pw);

    // Scheduler-related values (raw; -1 = not set, Windows default applies)
    Json sc = Json::object();
    sc.set("win32PrioritySeparation", DwOr(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\PriorityControl", L"Win32PrioritySeparation"));
    sc.set("systemResponsiveness", DwOr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile", L"SystemResponsiveness"));
    sc.set("networkThrottlingIndex", DwOr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile", L"NetworkThrottlingIndex"));
    o.set("scheduling", sc);
    return o;
}

// ================= GPU =================
Json Diag_Gpu() {
    Json o = Json::object(); Json arr = Json::array(); bool nvidia = false;
    IDXGIFactory1* f = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&f))) && f) {
        IDXGIAdapter1* a = nullptr;
        for (UINT i = 0; f->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; ++i) {
            DXGI_ADAPTER_DESC1 d{};
            if (SUCCEEDED(a->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                Json g = Json::object();
                g.set("name", Narrow(d.Description)); g.set("vendor", VendorName(d.VendorId));
                g.set("vramGb", static_cast<double>(d.DedicatedVideoMemory) / (1024.0 * 1024.0 * 1024.0));
                LARGE_INTEGER umd{};
                if (SUCCEEDED(a->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd))) {
                    char ver[48]; std::snprintf(ver, sizeof ver, "%u.%u.%u.%u", static_cast<unsigned>(HIWORD(umd.HighPart)), static_cast<unsigned>(LOWORD(umd.HighPart)), static_cast<unsigned>(HIWORD(umd.LowPart)), static_cast<unsigned>(LOWORD(umd.LowPart)));
                    g.set("driver", ver);   // UMD version; marketing driver number differs per vendor
                }
                if (d.VendorId == 0x10DE) nvidia = true;
                arr.push(g);
            }
            a->Release(); a = nullptr;
        }
        f->Release();
    }
    o.set("adapters", arr); o.set("nvidiaDetected", nvidia);
    // HwSchMode: 2 = HAGS on, 1 = off, -1 (missing) = driver default
    o.set("hwSchMode", DwOr(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"HwSchMode"));
    PowerPlan pl = ActivePlan();
    Json pw = Json::object(); pw.set("plan", pl.name);
    pw.set("pcieLinkState", PowerPair(pl, kSubPcie, kAspm));   // 0 off, 1 moderate power saving, 2 maximum power saving
    o.set("power", pw);
    return o;
}

// ================= services (query only) =================
namespace {
const char* StateName(DWORD s) {
    switch (s) { case SERVICE_STOPPED: return "stopped"; case SERVICE_RUNNING: return "running"; case SERVICE_PAUSED: return "paused";
                 case SERVICE_START_PENDING: return "starting"; case SERVICE_STOP_PENDING: return "stopping"; default: return "other"; }
}
const char* StartName(DWORD s) {
    switch (s) { case SERVICE_BOOT_START: return "boot"; case SERVICE_SYSTEM_START: return "system"; case SERVICE_AUTO_START: return "auto";
                 case SERVICE_DEMAND_START: return "manual"; case SERVICE_DISABLED: return "disabled"; default: return "unknown"; }
}
const wchar_t* const kServices[] = { L"SysMain", L"WSearch", L"DiagTrack", L"wuauserv", L"BITS", L"DoSvc", L"Spooler", L"WerSvc", L"XblAuthManager", L"XblGameSave" };
}

Json Diag_Services() {
    Json o = Json::object(); Json arr = Json::array();
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) { o.set("services", arr); o.set("error", "SCM_OPEN_FAILED"); return o; }
    for (const wchar_t* nm : kServices) {
        Json s = Json::object(); s.set("name", Narrow(nm));
        SC_HANDLE h = OpenServiceW(scm, nm, SERVICE_QUERY_STATUS | SERVICE_QUERY_CONFIG | SERVICE_ENUMERATE_DEPENDENTS);
        if (!h) { s.set("present", GetLastError() != ERROR_SERVICE_DOES_NOT_EXIST ? true : false); s.set("state", "unknown");
                  s.set("note", GetLastError() == ERROR_SERVICE_DOES_NOT_EXIST ? "not_installed" : "query_denied"); arr.push(s); continue; }
        s.set("present", true);
        SERVICE_STATUS_PROCESS sp{}; DWORD need = 0;
        if (QueryServiceStatusEx(h, SC_STATUS_PROCESS_INFO, reinterpret_cast<LPBYTE>(&sp), sizeof sp, &need)) s.set("state", StateName(sp.dwCurrentState)); else s.set("state", "unknown");
        // config: start type, display name, dependencies this service needs
        QueryServiceConfigW(h, nullptr, 0, &need);
        if (need) {
            std::vector<BYTE> b(need);
            auto* cfg = reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(b.data());
            if (QueryServiceConfigW(h, cfg, need, &need)) {
                s.set("display", Narrow(cfg->lpDisplayName ? cfg->lpDisplayName : L"")); s.set("startType", StartName(cfg->dwStartType));
                Json deps = Json::array();
                for (const wchar_t* d = cfg->lpDependencies; d && *d; d += wcslen(d) + 1) deps.push(Json(Narrow(*d == L'+' ? d + 1 : d)));
                s.set("dependsOn", deps);
            }
        }
        SERVICE_DELAYED_AUTO_START_INFO da{}; DWORD n2 = 0;
        if (QueryServiceConfig2W(h, SERVICE_CONFIG_DELAYED_AUTO_START_INFO, reinterpret_cast<LPBYTE>(&da), sizeof da, &n2)) s.set("delayed", da.fDelayedAutostart != 0);
        // running services that DEPEND ON this one: stopping/disabling it could break them
        DWORD bytes = 0, cnt = 0; Json dependents = Json::array();
        if (!EnumDependentServicesW(h, SERVICE_ACTIVE, nullptr, 0, &bytes, &cnt) && GetLastError() == ERROR_MORE_DATA && bytes) {
            std::vector<BYTE> b(bytes);
            if (EnumDependentServicesW(h, SERVICE_ACTIVE, reinterpret_cast<LPENUM_SERVICE_STATUSW>(b.data()), bytes, &bytes, &cnt)) {
                auto* e = reinterpret_cast<LPENUM_SERVICE_STATUSW>(b.data());
                for (DWORD i = 0; i < cnt && i < 20; ++i) dependents.push(Json(Narrow(e[i].lpServiceName)));
            }
        }
        s.set("activeDependents", dependents);
        CloseServiceHandle(h); arr.push(s);
    }
    CloseServiceHandle(scm);
    o.set("services", arr); return o;
}

Json Diagnostics_All() {
    Json r = Json::object();
    auto sect = [&](const char* k, Json (*fn)()) { try { r.set(k, fn()); } catch (...) { Json e = Json::object(); e.set("error", "DIAG_FAILED"); r.set(k, e); Log("diag_failed", k); } };
    sect("compat", Diag_Compat); sect("cpu", Diag_Cpu); sect("gpu", Diag_Gpu); sect("services", Diag_Services);
    return r;
}

} // namespace bc
