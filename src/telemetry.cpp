// Read-only telemetry. Every value is Measured via a documented Windows API or reported as unavailable (-1 / null).
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include "telemetry.hpp"
#include <winternl.h>
#include <dxgi1_4.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <powrprof.h>
#include <vector>
#include <algorithm>
#include <cmath>

namespace bc {
namespace {

// ----- CPU -----
ULONGLONG g_pi = 0, g_pk = 0, g_pu = 0; bool g_cpuInit = false;
double CpuUsage() {
    FILETIME i, k, u; if (!GetSystemTimes(&i, &k, &u)) return -1;
    auto q = [](FILETIME f) { ULARGE_INTEGER x; x.LowPart = f.dwLowDateTime; x.HighPart = f.dwHighDateTime; return x.QuadPart; };
    ULONGLONG ci = q(i), ck = q(k), cu = q(u);
    if (!g_cpuInit) { g_cpuInit = true; g_pi = ci; g_pk = ck; g_pu = cu; return 0; }
    ULONGLONG di = ci - g_pi, dt = (ck - g_pk) + (cu - g_pu);
    g_pi = ci; g_pk = ck; g_pu = cu;
    if (!dt) return 0;
    return std::clamp(100.0 * (1.0 - double(di) / double(dt)), 0.0, 100.0);
}
std::string RegString(HKEY root, const wchar_t* path, const wchar_t* name) {
    wchar_t buf[256]{}; DWORD sz = sizeof buf;
    if (RegGetValueW(root, path, name, RRF_RT_REG_SZ, nullptr, buf, &sz) == ERROR_SUCCESS) return Narrow(buf);
    return "";
}
int RegDword(HKEY root, const wchar_t* path, const wchar_t* name, int d) {
    DWORD v = 0, sz = sizeof v;
    if (RegGetValueW(root, path, name, RRF_RT_REG_DWORD | KEY_WOW64_64KEY, nullptr, &v, &sz) == ERROR_SUCCESS) return static_cast<int>(v);
    return d;
}
int PhysicalCores() {
    DWORD len = 0; GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &len);
    if (!len) return 0;
    std::vector<BYTE> buf(len);
    if (!GetLogicalProcessorInformationEx(RelationProcessorCore, reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()), &len)) return 0;
    int n = 0;
    for (DWORD off = 0; off < len;) { auto* p = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data() + off); ++n; off += p->Size; }
    return n;
}
std::string OsString(int& build) {
    OSVERSIONINFOEXW os{}; os.dwOSVersionInfoSize = sizeof os;
    using Fn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    auto fn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")));
    if (fn) fn(reinterpret_cast<PRTL_OSVERSIONINFOW>(&os));
    build = static_cast<int>(os.dwBuildNumber);
    // ProductName still says "Windows 10" on Windows 11; build >= 22000 is the reliable test.
    std::string name = os.dwBuildNumber >= 22000 ? "Windows 11" : "Windows 10";
    std::string ver = RegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"DisplayVersion");
    return name + (ver.empty() ? "" : " " + ver) + " (Build " + std::to_string(build) + ")";
}

// ----- GPU (DXGI for identity/VRAM, PDH for engine utilisation) -----
struct Gpu { std::string name; unsigned long long vramTotal; LUID luid; IDXGIAdapter3* a3; };
std::vector<Gpu> g_gpus;
PDH_HQUERY g_q = nullptr; PDH_HCOUNTER g_gpuCtr = nullptr, g_vramCtr = nullptr; bool g_pdhOk = false, g_vramOk = false;

double GpuUtil() {   // sum of 3D-engine utilisation across processes, clamped (Task Manager's method). Query is collected once per snapshot.
    if (!g_pdhOk) return -1;
    DWORD sz = 0, cnt = 0;
    PDH_STATUS s = PdhGetFormattedCounterArrayW(g_gpuCtr, PDH_FMT_DOUBLE, &sz, &cnt, nullptr);
    if (s != static_cast<PDH_STATUS>(PDH_MORE_DATA) || !sz) return -1;
    std::vector<BYTE> buf(sz);
    auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
    if (PdhGetFormattedCounterArrayW(g_gpuCtr, PDH_FMT_DOUBLE, &sz, &cnt, items) != ERROR_SUCCESS) return -1;
    double sum = 0;
    for (DWORD i = 0; i < cnt; ++i) if (items[i].FmtValue.CStatus == PDH_CSTATUS_VALID_DATA || items[i].FmtValue.CStatus == PDH_CSTATUS_NEW_DATA) sum += items[i].FmtValue.doubleValue;
    return std::clamp(sum, 0.0, 100.0);
}

// System-wide dedicated VRAM in use for one adapter (DXGI QueryVideoMemoryInfo only reports THIS process, so it is not used).
double VramUsedBytes(const LUID& luid) {
    if (!g_vramOk) return -1;
    DWORD sz = 0, cnt = 0;
    PDH_STATUS s = PdhGetFormattedCounterArrayW(g_vramCtr, PDH_FMT_DOUBLE, &sz, &cnt, nullptr);
    if (s != static_cast<PDH_STATUS>(PDH_MORE_DATA) || !sz) return -1;
    std::vector<BYTE> buf(sz);
    auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
    if (PdhGetFormattedCounterArrayW(g_vramCtr, PDH_FMT_DOUBLE, &sz, &cnt, items) != ERROR_SUCCESS) return -1;
    wchar_t key[64]; swprintf(key, 64, L"luid_0x%08lX_0x%08lX", static_cast<unsigned long>(luid.HighPart), static_cast<unsigned long>(luid.LowPart));
    double sum = 0; bool found = false;
    for (DWORD i = 0; i < cnt; ++i) {
        if (!items[i].szName || !wcsstr(items[i].szName, key)) continue;
        if (items[i].FmtValue.CStatus == PDH_CSTATUS_VALID_DATA || items[i].FmtValue.CStatus == PDH_CSTATUS_NEW_DATA) { sum += items[i].FmtValue.doubleValue; found = true; }
    }
    return found ? sum : -1;
}

std::wstring g_prevAdapters; 
Json AdaptersJson() {
    Json arr = Json::array();
    ULONG size = 16 * 1024; std::vector<BYTE> buf(size);
    ULONG r = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()), &size);
    if (r == ERROR_BUFFER_OVERFLOW) { buf.resize(size); r = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()), &size); }
    if (r != NO_ERROR) return arr;
    for (auto* a = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        Json o = Json::object();
        o.set("name", Narrow(a->FriendlyName ? a->FriendlyName : L"")); o.set("description", Narrow(a->Description ? a->Description : L""));
        // 0xFFFFFFFFFFFFFFFF means "unknown"
        unsigned long long sp = a->TransmitLinkSpeed; o.set("speedMbps", sp == ~0ULL ? 0.0 : double(sp / 1000000ULL));
        o.set("wifi", a->IfType == IF_TYPE_IEEE80211);
        arr.push(o);
    }
    return arr;
}

} // namespace

void Telemetry_Init() {
    IDXGIFactory1* f = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&f)))) {
        IDXGIAdapter1* a = nullptr;
        for (UINT i = 0; f->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; ++i) {
            DXGI_ADAPTER_DESC1 d{}; a->GetDesc1(&d);
            if (!(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                IDXGIAdapter3* a3 = nullptr; a->QueryInterface(__uuidof(IDXGIAdapter3), reinterpret_cast<void**>(&a3));
                g_gpus.push_back({ Narrow(d.Description), static_cast<unsigned long long>(d.DedicatedVideoMemory), d.AdapterLuid, a3 });
            }
            a->Release();
        }
        f->Release();
    }
    if (PdhOpenQueryW(nullptr, 0, &g_q) == ERROR_SUCCESS) {
        g_pdhOk = PdhAddEnglishCounterW(g_q, L"\\GPU Engine(*engtype_3D)\\Utilization Percentage", 0, &g_gpuCtr) == ERROR_SUCCESS;
        g_vramOk = PdhAddEnglishCounterW(g_q, L"\\GPU Adapter Memory(*)\\Dedicated Usage", 0, &g_vramCtr) == ERROR_SUCCESS;
        PdhCollectQueryData(g_q);
    }
    CpuUsage();
}

Json Telemetry_Snapshot() {
    Json j = Json::object();
    MEMORYSTATUSEX m{}; m.dwLength = sizeof m; GlobalMemoryStatusEx(&m);
    j.set("cpu", CpuUsage());
    j.set("ram", m.ullTotalPhys ? 100.0 * double(m.ullTotalPhys - m.ullAvailPhys) / double(m.ullTotalPhys) : 0.0);
    j.set("ramUsedGb", double(m.ullTotalPhys - m.ullAvailPhys) / 1073741824.0);
    j.set("ramTotalGb", double(m.ullTotalPhys) / 1073741824.0);
    if (g_q && (g_pdhOk || g_vramOk)) PdhCollectQueryData(g_q);
    j.set("gpu", GpuUtil());

    Json gpus = Json::array(); double vramPct = -1;
    for (auto& g : g_gpus) {
        Json o = Json::object(); o.set("name", g.name); o.set("vramTotalGb", double(g.vramTotal) / 1073741824.0);
        double used = VramUsedBytes(g.luid);
        if (used >= 0) {
            o.set("vramUsedGb", used / 1073741824.0);
            if (g.vramTotal && vramPct < 0) vramPct = std::clamp(100.0 * used / double(g.vramTotal), 0.0, 100.0);
        }
        gpus.push(o);
    }
    j.set("gpus", gpus); j.set("vramPct", vramPct);

    static std::string cpuName = RegString(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString");
    static int phys = PhysicalCores(); static int build = 0; static std::string os = OsString(build);
    SYSTEM_INFO si{}; GetNativeSystemInfo(&si);
    j.set("cpuName", cpuName); j.set("cores", phys); j.set("threads", static_cast<int>(si.dwNumberOfProcessors));
    j.set("os", os); j.set("build", build);
    j.set("edition", RegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"EditionID"));
    j.set("arch", si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ? "x64" : si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64 ? "ARM64" : "x86");
    // HAGS: 2 = on, 1 = off, absent = driver default
    j.set("hags", RegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"HwSchMode", 0));
    GUID* g = nullptr; std::string plan;
    if (PowerGetActiveScheme(nullptr, &g) == ERROR_SUCCESS && g) {
        wchar_t buf[256]{}; DWORD sz = sizeof buf;
        if (PowerReadFriendlyName(nullptr, g, nullptr, nullptr, reinterpret_cast<PUCHAR>(buf), &sz) == ERROR_SUCCESS) plan = Narrow(buf);
        LocalFree(g);
    }
    j.set("powerPlan", plan); j.set("elevated", IsElevated());
    j.set("adapters", AdaptersJson());
    return j;
}

Json Ping_Run(int preset) {
    static const char* names[] = { "1.1.1.1", "8.8.8.8", "9.9.9.9" };
    static const unsigned char ips[3][4] = { {1,1,1,1}, {8,8,8,8}, {9,9,9,9} };
    if (preset < 0 || preset > 2) preset = 0;
    IPAddr dest = ips[preset][0] | (ips[preset][1] << 8) | (ips[preset][2] << 16) | (static_cast<unsigned>(ips[preset][3]) << 24);
    HANDLE h = IcmpCreateFile();
    Json res = Json::object(); res.set("target", names[preset]);
    if (h == INVALID_HANDLE_VALUE) { res.set("error", "ICMP_UNAVAILABLE"); return res; }
    const int N = 10; std::vector<double> rtt; std::vector<int> successfulProbeIndexes; int lost = 0;
    char payload[32] = "BLACKCORE-PING";
    std::vector<BYTE> reply(sizeof(ICMP_ECHO_REPLY) + sizeof payload + 8);
    for (int i = 0; i < N; ++i) {
        DWORD r = IcmpSendEcho(h, dest, payload, sizeof payload, nullptr, reply.data(), static_cast<DWORD>(reply.size()), 1000);
        auto* er = reinterpret_cast<ICMP_ECHO_REPLY*>(reply.data());
        if (r > 0 && er->Status == IP_SUCCESS) {
            rtt.push_back(double(er->RoundTripTime));
            successfulProbeIndexes.push_back(i);
        } else ++lost;
        Sleep(120);
    }
    IcmpCloseHandle(h);
    Json samples = Json::array(); for (double v : rtt) samples.push(v);
    res.set("sent", N); res.set("lost", lost); res.set("samples", samples);
    if (!rtt.empty()) {
        double mn = *std::min_element(rtt.begin(), rtt.end()), mx = *std::max_element(rtt.begin(), rtt.end());
        double avg = 0; for (double v : rtt) avg += v; avg /= double(rtt.size());
        // Do not treat RTT samples separated by a lost probe as adjacent jitter samples.
        double jit = 0; size_t jitterPairs = 0;
        for (size_t i = 1; i < rtt.size(); ++i) {
            if (successfulProbeIndexes[i] == successfulProbeIndexes[i - 1] + 1) {
                jit += std::fabs(rtt[i] - rtt[i - 1]);
                ++jitterPairs;
            }
        }
        res.set("min", mn); res.set("avg", avg); res.set("max", mx);
        res.set("jitter", jitterPairs ? jit / double(jitterPairs) : -1.0);
    }
    return res;
}

} // namespace bc
