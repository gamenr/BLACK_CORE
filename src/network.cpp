// Network diagnostics (read-only) and DNS benchmark. Link with ws2_32 and iphlpapi.
#include "network.hpp"
#include "dnsproto.hpp"
#include "diaglogic.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <vector>
#include <string>
#include <thread>
#include <algorithm>
#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "iphlpapi.lib")
#endif

namespace bc {
namespace {

int RegDwOr(HKEY root, const wchar_t* path, const wchar_t* name) {
    DWORD v = 0, sz = sizeof v;
    return RegGetValueW(root, path, name, RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &v, &sz) == ERROR_SUCCESS ? static_cast<int>(v) : -1;
}
bool RegSz(HKEY k, const wchar_t* name, std::wstring& out) {
    wchar_t b[256]{}; DWORD sz = sizeof b - sizeof(wchar_t), t = 0;
    if (RegQueryValueExW(k, name, nullptr, &t, reinterpret_cast<LPBYTE>(b), &sz) != ERROR_SUCCESS || t != REG_SZ) return false;
    out = b; return true;
}
std::string IpToString(const SOCKADDR* sa) {
    char buf[64]{};
    if (sa->sa_family == AF_INET) InetNtopA(AF_INET, &reinterpret_cast<const SOCKADDR_IN*>(sa)->sin_addr, buf, sizeof buf);
    else if (sa->sa_family == AF_INET6) InetNtopA(AF_INET6, &reinterpret_cast<const SOCKADDR_IN6*>(sa)->sin6_addr, buf, sizeof buf);
    return buf;
}
const char* IfTypeName(DWORD t) { switch (t) { case IF_TYPE_ETHERNET_CSMACD: return "ethernet"; case IF_TYPE_IEEE80211: return "wifi"; default: return "other"; } }

struct Adapter { std::string name, desc, type, guid; bool up = false, dhcp = false; unsigned long long rxMbps = 0, txMbps = 0; unsigned mtu = 0; std::vector<std::string> dns, gateways; };

std::vector<Adapter> EnumAdapters() {
    std::vector<Adapter> out; ULONG len = 16 * 1024; std::vector<BYTE> buf;
    for (int tries = 0; tries < 3; ++tries) {
        buf.assign(len, 0);
        ULONG r = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST, nullptr, reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()), &len);
        if (r == ERROR_BUFFER_OVERFLOW) continue; if (r != NO_ERROR) return out; break;
    }
    for (auto* a = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()); a; a = a->Next) {
        if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK || a->IfType == IF_TYPE_TUNNEL) continue;
        Adapter x; x.name = Narrow(a->FriendlyName ? a->FriendlyName : L""); x.desc = Narrow(a->Description ? a->Description : L"");
        x.type = IfTypeName(a->IfType); x.guid = a->AdapterName ? a->AdapterName : ""; x.up = a->OperStatus == IfOperStatusUp;
        x.dhcp = (a->Flags & IP_ADAPTER_DHCP_ENABLED) != 0; x.mtu = a->Mtu;
        x.rxMbps = a->ReceiveLinkSpeed == static_cast<ULONG64>(-1) ? 0 : a->ReceiveLinkSpeed / 1000000ULL; x.txMbps = a->TransmitLinkSpeed == static_cast<ULONG64>(-1) ? 0 : a->TransmitLinkSpeed / 1000000ULL;
        for (auto* d = a->FirstDnsServerAddress; d; d = d->Next) if (d->Address.lpSockaddr) x.dns.push_back(IpToString(d->Address.lpSockaddr));
        for (auto* g = a->FirstGatewayAddress; g; g = g->Next) if (g->Address.lpSockaddr) x.gateways.push_back(IpToString(g->Address.lpSockaddr));
        out.push_back(std::move(x));
    }
    return out;
}
bool IsIpv4(const std::string& s) { IN_ADDR a{}; return InetPtonA(AF_INET, s.c_str(), &a) == 1; }

// Driver keywords (standardized "*" values) of present network adapters. Read-only.
Json AdapterDriverKeys() {
    Json arr = Json::array();
    const wchar_t* cls = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e972-e325-11cd-be10-08002be10318}";
    HKEY root = nullptr; if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, cls, 0, KEY_ENUMERATE_SUB_KEYS | KEY_WOW64_64KEY, &root) != ERROR_SUCCESS) return arr;
    for (DWORD i = 0; i < 64; ++i) {
        wchar_t sub[32]{}; DWORD n = 32; if (RegEnumKeyExW(root, i, sub, &n, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        if (wcslen(sub) != 4) continue;                                        // skips "Configuration"/"Properties"
        HKEY k = nullptr; if (RegOpenKeyExW(root, sub, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &k) != ERROR_SUCCESS) continue;
        std::wstring desc, guid; if (!RegSz(k, L"DriverDesc", desc) || !RegSz(k, L"NetCfgInstanceId", guid)) { RegCloseKey(k); continue; }
        Json o = Json::object(); o.set("description", Narrow(desc)); o.set("guid", Narrow(guid));
        static const wchar_t* const kKeys[] = { L"*EEE", L"*FlowControl", L"*InterruptModeration", L"*RSS", L"*SpeedDuplex", L"*GreenEthernet", L"*WakeOnMagicPacket" };
        Json kw = Json::object();
        for (const wchar_t* key : kKeys) { std::wstring v; if (RegSz(k, key, v)) kw.set(Narrow(key), Narrow(v)); }
        o.set("keywords", kw);
        DWORD pnp = 0, sz = sizeof pnp, t = 0;
        if (RegQueryValueExW(k, L"PnPCapabilities", nullptr, &t, reinterpret_cast<LPBYTE>(&pnp), &sz) == ERROR_SUCCESS && t == REG_DWORD) o.set("pnpCapabilities", static_cast<unsigned>(pnp));
        Json f = Json::array();
        auto add = [&](const char* c) { Json x = Json::object(); x.set("code", c); x.set("severity", "info"); f.push(x); };
        if (kw.getString("*EEE") == "1") add("ADAPTER_EEE_ENABLED");                     // can add wake latency on some NICs
        if (kw.getString("*InterruptModeration") == "1") add("ADAPTER_INTERRUPT_MODERATION_ON");   // trades latency for lower CPU use
        if (kw.getString("*GreenEthernet") == "1") add("ADAPTER_GREEN_ETHERNET_ON");
        if (!o.find("pnpCapabilities") || (pnp & 0x18) == 0) add("ADAPTER_MAY_SLEEP_TO_SAVE_POWER");
        o.set("findings", f); arr.push(o); RegCloseKey(k);
    }
    RegCloseKey(root); return arr;
}

// One UDP lookup. Returns latency in ms, or <0 on timeout / bad reply.
double DnsLookup(const std::string& server, const std::string& host, uint16_t id) {
    auto q = BuildDnsQuery(id, host); if (q.empty()) return -1;
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); if (s == INVALID_SOCKET) return -1;
    DWORD to = 1000; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&to), sizeof to);
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(53);
    if (InetPtonA(AF_INET, server.c_str(), &a.sin_addr) != 1) { closesocket(s); return -1; }
    LARGE_INTEGER f, t0, t1; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
    double ms = -1;
    if (sendto(s, reinterpret_cast<const char*>(q.data()), static_cast<int>(q.size()), 0, reinterpret_cast<sockaddr*>(&a), sizeof a) == static_cast<int>(q.size())) {
        uint8_t buf[512]; sockaddr_in from{}; int fl = sizeof from;
        for (int tries = 0; tries < 3; ++tries) {                               // ignore stray datagrams until ours or timeout
            int n = recvfrom(s, reinterpret_cast<char*>(buf), sizeof buf, 0, reinterpret_cast<sockaddr*>(&from), &fl);
            if (n <= 0) break; if (from.sin_addr.s_addr != a.sin_addr.s_addr) continue;
            QueryPerformanceCounter(&t1);
            if (DnsSuccess(ParseDnsReply(buf, static_cast<size_t>(n), id))) ms = static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart);
            break;
        }
    }
    closesocket(s); return ms;
}

} // namespace

Json Net_Diagnostics() {
    Json o = Json::object(); Json adapters = Json::array();
    for (const auto& a : EnumAdapters()) {
        Json x = Json::object(); x.set("name", a.name); x.set("description", a.desc); x.set("type", a.type); x.set("guid", a.guid); x.set("up", a.up);
        x.set("dhcp", a.dhcp); x.set("mtu", a.mtu); x.set("rxMbps", a.rxMbps); x.set("txMbps", a.txMbps);
        Json d = Json::array(); for (const auto& s : a.dns) d.push(Json(s)); x.set("dns", d);
        Json g = Json::array(); for (const auto& s : a.gateways) g.push(Json(s)); x.set("gateways", g);
        adapters.push(x);
    }
    o.set("adapters", adapters);
    const wchar_t* tp = L"SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters";
    Json tcp = Json::object();
    const int tw = RegDwOr(HKEY_LOCAL_MACHINE, tp, L"TcpTimedWaitDelay"), mup = RegDwOr(HKEY_LOCAL_MACHINE, tp, L"MaxUserPort");
    tcp.set("tcpTimedWaitDelay", tw); tcp.set("maxUserPort", mup);
    // TcpAckFrequency / TCPNoDelay live under each interface key; report the strongest value found (-1 = not set anywhere)
    int ack = -1, nodelay = -1; HKEY ik = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, (std::wstring(tp) + L"\\Interfaces").c_str(), 0, KEY_ENUMERATE_SUB_KEYS | KEY_WOW64_64KEY, &ik) == ERROR_SUCCESS) {
        for (DWORD i = 0; i < 64; ++i) {
            wchar_t sub[96]{}; DWORD n = 96; if (RegEnumKeyExW(ik, i, sub, &n, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            const std::wstring p = std::wstring(tp) + L"\\Interfaces\\" + sub;
            int a = RegDwOr(HKEY_LOCAL_MACHINE, p.c_str(), L"TcpAckFrequency"), d = RegDwOr(HKEY_LOCAL_MACHINE, p.c_str(), L"TCPNoDelay");
            if (a >= 0) ack = a; if (d >= 0) nodelay = d;
        }
        RegCloseKey(ik);
    }
    tcp.set("tcpAckFrequency", ack); tcp.set("tcpNoDelay", nodelay);
    tcp.set("findings", TcpFindings(ack, nodelay, mup, tw));
    o.set("tcp", tcp);
    o.set("driver", AdapterDriverKeys());
    return o;
}

Json Net_DnsBenchmark() {
    WSADATA wsa{}; Json out = Json::object();
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) { out.set("error", "WSA_FAILED"); return out; }
    struct Srv { std::string ip, label; bool system; Json result; };
    std::vector<Srv> servers = { { "1.1.1.1", "Cloudflare", false, {} }, { "8.8.8.8", "Google", false, {} }, { "9.9.9.9", "Quad9", false, {} }, { "208.67.222.222", "OpenDNS", false, {} } };
    for (const auto& a : EnumAdapters()) if (a.up) for (const auto& d : a.dns) {
        if (!IsIpv4(d)) continue;                                              // IPv4 resolvers only (fe80:: etc. skipped)
        bool dup = false; for (auto& s : servers) if (s.ip == d) { s.system = true; dup = true; }
        if (!dup && servers.size() < 8) servers.push_back({ d, "System DNS", true, {} });
    }
    static const char* const kHosts[] = { "www.google.com", "www.microsoft.com", "www.wikipedia.org" };   // fixed allowlist
    std::vector<std::thread> th;
    for (auto& s : servers) th.emplace_back([&s] {
        std::vector<double> ok; int sent = 0; uint16_t id = static_cast<uint16_t>(0x4000 + (GetTickCount() & 0xFFF));
        for (const char* h : kHosts) {
            DnsLookup(s.ip, h, id++);                                          // warm-up: fills the resolver cache, not counted
            for (int i = 0; i < 4; ++i) { ++sent; double ms = DnsLookup(s.ip, h, id++); if (ms >= 0) ok.push_back(ms); }
        }
        s.result = SummarizeLatencies(ok, sent);
    });
    for (auto& t : th) t.join();
    WSACleanup();
    std::sort(servers.begin(), servers.end(), [](const Srv& a, const Srv& b) {
        const bool ao = a.result.getNumber("ok") > 0, bo = b.result.getNumber("ok") > 0; if (ao != bo) return ao;
        return a.result.getNumber("medianMs", 1e9) < b.result.getNumber("medianMs", 1e9); });
    Json arr = Json::array(); double sysBest = 1e9;
    for (auto& s : servers) {
        Json o = s.result; o.set("server", s.ip); o.set("label", s.label); o.set("system", s.system); arr.push(o);
        if (s.system && o.getNumber("ok") > 0) sysBest = std::min(sysBest, o.getNumber("medianMs", 1e9));
    }
    out.set("servers", arr); out.set("hosts", 3); out.set("samplesPerHost", 4);
    out.set("note", "Cached lookups (one warm-up per host). Measures resolver speed from this PC only; nothing was changed.");
    if (arr.size() && arr.at(0).getNumber("ok") > 0) {
        Json best = Json::object(); best.set("server", arr.at(0).getString("server")); best.set("label", arr.at(0).getString("label")); best.set("medianMs", arr.at(0).getNumber("medianMs"));
        // only suggest a switch when the gain is real (>20% and >=3 ms); small differences are noise
        const double m = arr.at(0).getNumber("medianMs");
        best.set("worthSwitching", sysBest < 1e9 && !arr.at(0).getBool("system") && m < sysBest * 0.8 && sysBest - m >= 3.0);
        out.set("fastest", best);
    }
    return out;
}

} // namespace bc
