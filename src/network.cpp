// Network diagnostics (read-only) and DNS benchmark. Link with ws2_32 and iphlpapi.
#include "network.hpp"
#include "dnsproto.hpp"
#include "diaglogic.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <mutex>
#include <map>
#include <vector>
#include <string>
#include <thread>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string.h>
#include <cwchar>
#include <chrono>
#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "iphlpapi.lib")
#endif

namespace bc {
namespace {

struct RegDwordResult {
    int value = -1;
    const char* state = "not_set"; // valid | not_set | read_error | invalid_type
    DWORD error = ERROR_SUCCESS;
};
RegDwordResult ReadRegDword(HKEY root, const wchar_t* path, const wchar_t* name) {
    DWORD v = 0, sz = sizeof v;
    const LSTATUS rc = RegGetValueW(root, path, name, RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY,
                                    nullptr, &v, &sz);
    if (rc == ERROR_SUCCESS) return { static_cast<int>(v), "valid", ERROR_SUCCESS };
    if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND)
        return { -1, "not_set", static_cast<DWORD>(rc) };
    if (rc == ERROR_UNSUPPORTED_TYPE || rc == ERROR_DATATYPE_MISMATCH)
        return { -1, "invalid_type", static_cast<DWORD>(rc) };
    return { -1, "read_error", static_cast<DWORD>(rc) };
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

std::vector<Adapter> EnumAdapters(ULONG& error) {
    std::vector<Adapter> out;
    ULONG len = 16 * 1024;
    std::vector<BYTE> buf;
    ULONG r = ERROR_BUFFER_OVERFLOW;
    for (int tries = 0; tries < 5; ++tries) {
        buf.assign(len, 0);
        ULONG supplied = len;
        r = GetAdaptersAddresses(AF_UNSPEC,
            GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST,
            nullptr, reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()), &supplied);
        if (r == NO_ERROR) { len = supplied; break; }
        if (r != ERROR_BUFFER_OVERFLOW) { error = r; return out; }
        if (supplied <= len) { error = ERROR_BUFFER_OVERFLOW; return out; }
        len = supplied;
    }
    if (r != NO_ERROR) { error = r; return out; }
    error = NO_ERROR;
    for (auto* a = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()); a; a = a->Next) {
        if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK || a->IfType == IF_TYPE_TUNNEL) continue;
        Adapter x; x.name = Narrow(a->FriendlyName ? a->FriendlyName : L""); x.desc = Narrow(a->Description ? a->Description : L"");
        x.type = IfTypeName(a->IfType); x.guid = a->AdapterName ? a->AdapterName : ""; x.up = a->OperStatus == IfOperStatusUp;
        x.dhcp = (a->Flags & IP_ADAPTER_DHCP_ENABLED) != 0; x.mtu = a->Mtu;
        x.rxMbps = a->ReceiveLinkSpeed == static_cast<ULONG64>(-1) ? 0 : a->ReceiveLinkSpeed / 1000000ULL;
        x.txMbps = a->TransmitLinkSpeed == static_cast<ULONG64>(-1) ? 0 : a->TransmitLinkSpeed / 1000000ULL;
        for (auto* d = a->FirstDnsServerAddress; d; d = d->Next)
            if (d->Address.lpSockaddr) { auto ip = IpToString(d->Address.lpSockaddr); if (!ip.empty()) x.dns.push_back(ip); }
        for (auto* g = a->FirstGatewayAddress; g; g = g->Next)
            if (g->Address.lpSockaddr) { auto ip = IpToString(g->Address.lpSockaddr); if (!ip.empty()) x.gateways.push_back(ip); }
        out.push_back(std::move(x));
    }
    return out;
}
bool IsIpv4(const std::string& s) { IN_ADDR a{}; return InetPtonA(AF_INET, s.c_str(), &a) == 1; }
std::string GuidOnly(const std::string& value) {
    const size_t open = value.find('{');
    const size_t close = open == std::string::npos ? std::string::npos : value.find('}', open + 1);
    return (open != std::string::npos && close != std::string::npos) ? value.substr(open, close - open + 1) : value;
}

// Driver keywords (standardized "*" values) of present network adapters. Read-only.
Json AdapterDriverKeys(const std::vector<Adapter>& adapters) {
    Json arr = Json::array();
    const wchar_t* cls = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e972-e325-11cd-be10-08002be10318}";
    HKEY root = nullptr; if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, cls, 0, KEY_ENUMERATE_SUB_KEYS | KEY_WOW64_64KEY, &root) != ERROR_SUCCESS) return arr;
    DWORD subkeyCount = 0;
    if (RegQueryInfoKeyW(root, nullptr, nullptr, nullptr, &subkeyCount, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
        RegCloseKey(root); return arr;
    }
    for (DWORD i = 0; i < subkeyCount; ++i) {
        wchar_t sub[32]{}; DWORD n = static_cast<DWORD>(sizeof(sub) / sizeof(sub[0]));
        if (RegEnumKeyExW(root, i, sub, &n, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) continue;
        if (wcslen(sub) != 4) continue;                                        // skips "Configuration"/"Properties"
        HKEY k = nullptr; if (RegOpenKeyExW(root, sub, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &k) != ERROR_SUCCESS) continue;
        std::wstring desc, guid; if (!RegSz(k, L"DriverDesc", desc) || !RegSz(k, L"NetCfgInstanceId", guid)) { RegCloseKey(k); continue; }
        const std::string guidUtf8 = Narrow(guid);
        const bool isPresent = std::any_of(adapters.begin(), adapters.end(), [&](const Adapter& a) {
            const auto adapterGuid = GuidOnly(a.guid);
            const auto registryGuid = GuidOnly(guidUtf8);
            return !_stricmp(adapterGuid.c_str(), registryGuid.c_str());
        });
        if (!isPresent) { RegCloseKey(k); continue; }
        Json o = Json::object(); o.set("description", Narrow(desc)); o.set("guid", Narrow(guid));
        static const wchar_t* const kKeys[] = { L"*EEE", L"*FlowControl", L"*InterruptModeration", L"*RSS", L"*SpeedDuplex", L"*GreenEthernet", L"*WakeOnMagicPacket" };
        Json kw = Json::object();
        for (const wchar_t* key : kKeys) { std::wstring v; if (RegSz(k, key, v)) kw.set(Narrow(key), Narrow(v)); }
        o.set("keywords", kw);
        DWORD pnp = 0, sz = sizeof pnp, t = 0;
        if (RegQueryValueExW(k, L"PnPCapabilities", nullptr, &t, reinterpret_cast<LPBYTE>(&pnp), &sz) == ERROR_SUCCESS && t == REG_DWORD) o.set("pnpCapabilities", Json(static_cast<unsigned long long>(pnp)));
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
    LARGE_INTEGER f{}, t0{}, t1{};
    if (!QueryPerformanceFrequency(&f) || f.QuadPart <= 0 || !QueryPerformanceCounter(&t0)) {
        closesocket(s); return -1;
    }
    double ms = -1;
    if (sendto(s, reinterpret_cast<const char*>(q.data()), static_cast<int>(q.size()), 0, reinterpret_cast<sockaddr*>(&a), sizeof a) == static_cast<int>(q.size())) {
        uint8_t buf[512]; sockaddr_in from{}; int fl = sizeof from;
        for (int tries = 0; tries < 3; ++tries) {                               // ignore stray datagrams until ours or timeout
            fl = sizeof from;
            int n = recvfrom(s, reinterpret_cast<char*>(buf), sizeof buf, 0, reinterpret_cast<sockaddr*>(&from), &fl);
            if (n <= 0) break;
            if (from.sin_addr.s_addr != a.sin_addr.s_addr || from.sin_port != htons(53)) continue;
            if (!QueryPerformanceCounter(&t1)) break;
            if (DnsSuccess(ParseDnsReply(buf, static_cast<size_t>(n), id, host))) ms = static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart);
            break;
        }
    }
    closesocket(s); return ms;
}

} // namespace

Json Net_Diagnostics() {
    Json o = Json::object();
    WSADATA wsa{};
    const int wsaStatus = WSAStartup(MAKEWORD(2, 2), &wsa);
    if (wsaStatus != 0) {
        o.set("error", "WSA_FAILED");
        o.set("wsaCode", wsaStatus);
        o.set("adapters", Json::array());
        o.set("tcp", Json::object());
        o.set("driver", Json::array());
        return o;
    }
    struct WsaCleanup { ~WsaCleanup() { WSACleanup(); } } cleanup;

    ULONG adapterError = NO_ERROR;
    const auto adapterList = EnumAdapters(adapterError);
    Json adapters = Json::array();
    for (const auto& a : adapterList) {
        Json x = Json::object(); x.set("name", a.name); x.set("description", a.desc); x.set("type", a.type); x.set("guid", a.guid); x.set("up", a.up);
        x.set("dhcp", a.dhcp); x.set("mtu", a.mtu); x.set("rxMbps", a.rxMbps); x.set("txMbps", a.txMbps);
        Json d = Json::array(); for (const auto& v : a.dns) d.push(Json(v)); x.set("dns", d);
        Json g = Json::array(); for (const auto& v : a.gateways) g.push(Json(v)); x.set("gateways", g);
        adapters.push(x);
    }
    o.set("adapters", adapters);
    if (adapterError != NO_ERROR) o.set("adapterError", Json(static_cast<unsigned long long>(adapterError)));

    const wchar_t* tp = L"SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters";
    Json tcp = Json::object();
    const auto twResult = ReadRegDword(HKEY_LOCAL_MACHINE, tp, L"TcpTimedWaitDelay");
    const auto mupResult = ReadRegDword(HKEY_LOCAL_MACHINE, tp, L"MaxUserPort");
    const int tw = twResult.value, mup = mupResult.value;
    tcp.set("tcpTimedWaitDelay", tw); tcp.set("tcpTimedWaitDelayState", twResult.state);
    tcp.set("maxUserPort", mup); tcp.set("maxUserPortState", mupResult.state);
    if (twResult.state != std::string("valid") && twResult.state != std::string("not_set"))
        tcp.set("tcpTimedWaitDelayError", Json(static_cast<unsigned long long>(twResult.error)));
    if (mupResult.state != std::string("valid") && mupResult.state != std::string("not_set"))
        tcp.set("maxUserPortError", Json(static_cast<unsigned long long>(mupResult.error)));

    Json interfaceValues = Json::array();
    int ack = -1, nodelay = -1;
    for (const auto& adapter : adapterList) {
        if (adapter.guid.empty()) continue;
        const std::string normalizedGuid = GuidOnly(adapter.guid);
        std::wstring guid(normalizedGuid.begin(), normalizedGuid.end());
        const std::wstring path = std::wstring(tp) + L"\\Interfaces\\" + guid;
        const auto aResult = ReadRegDword(HKEY_LOCAL_MACHINE, path.c_str(), L"TcpAckFrequency");
        const auto dResult = ReadRegDword(HKEY_LOCAL_MACHINE, path.c_str(), L"TCPNoDelay");
        const int a = aResult.value, d = dResult.value;
        Json item = Json::object(); item.set("guid", adapter.guid); item.set("name", adapter.name);
        item.set("tcpAckFrequency", a); item.set("tcpAckFrequencyState", aResult.state);
        item.set("tcpNoDelay", d); item.set("tcpNoDelayState", dResult.state);
        if (aResult.state != std::string("valid") && aResult.state != std::string("not_set"))
            item.set("tcpAckFrequencyError", Json(static_cast<unsigned long long>(aResult.error)));
        if (dResult.state != std::string("valid") && dResult.state != std::string("not_set"))
            item.set("tcpNoDelayError", Json(static_cast<unsigned long long>(dResult.error)));
        interfaceValues.push(item);
        if (a >= 0 && ack < 0) ack = a;
        if (d >= 0 && nodelay < 0) nodelay = d;
    }
    tcp.set("interfaces", interfaceValues);
    tcp.set("tcpAckFrequency", ack); tcp.set("tcpNoDelay", nodelay);
    tcp.set("findings", TcpFindings(ack, nodelay, mup, tw));
    o.set("tcp", tcp);
    o.set("driver", AdapterDriverKeys(adapterList));
    return o;
}

Json Net_DnsBenchmark() {
    WSADATA wsa{}; Json out = Json::object();
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) { out.set("error", "WSA_FAILED"); return out; }
    struct Srv { std::string ip, label; bool system; Json result; };
    std::vector<Srv> servers = { { "1.1.1.1", "Cloudflare", false, {} }, { "8.8.8.8", "Google", false, {} }, { "9.9.9.9", "Quad9", false, {} }, { "208.67.222.222", "OpenDNS", false, {} } };
    ULONG adapterError = NO_ERROR;
    const auto adapters = EnumAdapters(adapterError);
    for (const auto& a : adapters) if (a.up) for (const auto& d : a.dns) {
        if (!IsIpv4(d)) continue;                                              // IPv4 resolvers only (fe80:: etc. skipped)
        bool dup = false; for (auto& s : servers) if (s.ip == d) { s.system = true; dup = true; }
        if (!dup && servers.size() < 8) servers.push_back({ d, "System DNS", true, {} });
    }
    static const char* const kHosts[] = { "www.google.com", "www.microsoft.com", "www.wikipedia.org" };   // fixed allowlist
    std::vector<std::thread> th;
    for (auto& s : servers) {
        Srv* server = &s; // vector is stable now; capture the element address, not the loop reference variable
        th.emplace_back([server] {
            std::vector<double> ok; int sent = 0; uint16_t id = static_cast<uint16_t>(0x4000 + (GetTickCount() & 0xFFF));
            for (const char* h : kHosts) {
                DnsLookup(server->ip, h, id++);                                // warm-up: fills the resolver cache, not counted
                for (int i = 0; i < 4; ++i) { ++sent; double ms = DnsLookup(server->ip, h, id++); if (ms >= 0) ok.push_back(ms); }
            }
            server->result = SummarizeLatencies(ok, sent);
        });
    }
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
    if (adapterError != NO_ERROR) out.set("adapterError", Json(static_cast<unsigned long long>(adapterError)));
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


namespace {
struct CounterSample { ULONG64 inBytes = 0, outBytes = 0; ULONGLONG tick = 0; };
std::mutex g_monitorMutex;
std::map<NET_IFINDEX, CounterSample> g_lastCounters;

Json GatewayProbe(const std::string& gateway) {
    Json out = Json::object(); out.set("gateway", gateway);
    IN_ADDR dst{}; if (InetPtonA(AF_INET, gateway.c_str(), &dst) != 1) { out.set("state", "unsupported_address"); return out; }
    HANDLE h = IcmpCreateFile(); if (h == INVALID_HANDLE_VALUE) { out.set("state", "icmp_unavailable"); out.set("win32Error", static_cast<unsigned>(GetLastError())); return out; }
    std::vector<double> times; unsigned sent = 0, received = 0;
    char payload[] = "BLACKCORE-NET-MONITOR";
    for (unsigned i = 0; i < 4; ++i) {
        ++sent; ICMP_ECHO_REPLY reply{};
        DWORD n = IcmpSendEcho(h, dst.S_un.S_addr, payload, static_cast<WORD>(sizeof(payload)), nullptr, &reply, sizeof(reply), 900);
        if (n && reply.Status == IP_SUCCESS) { ++received; times.push_back(static_cast<double>(reply.RoundTripTime)); }
    }
    IcmpCloseHandle(h);
    out.set("sent", static_cast<unsigned>(sent)); out.set("received", static_cast<unsigned>(received)); out.set("lost", static_cast<unsigned>(sent-received));
    out.set("lossPercent", sent ? 100.0 * (sent-received) / sent : 0.0);
    if (!times.empty()) {
        std::sort(times.begin(), times.end()); double sum=0; for(double v:times) sum+=v;
        out.set("minMs", times.front()); out.set("avgMs", sum/times.size()); out.set("maxMs", times.back());
        double jitter=0; for(size_t i=1;i<times.size();++i) jitter += std::abs(times[i]-times[i-1]);
        out.set("jitterMs", times.size()>1 ? jitter/(times.size()-1) : 0.0); out.set("state", "ok");
    } else out.set("state", "no_reply");
    return out;
}
}

Json Net_ThroughputObserve(unsigned seconds, std::string& err) {
    if (seconds < 3 || seconds > 30) { err = "BAD_DURATION"; return Json(); }
    PMIB_IF_TABLE2 first = nullptr;
    if (GetIfTable2(&first) != NO_ERROR || !first) { err = "IF_TABLE_FAILED"; return Json(); }
    struct Totals { ULONG64 rx = 0, tx = 0; unsigned active = 0; };
    auto sum = [](PMIB_IF_TABLE2 table) {
        Totals t;
        for (ULONG i = 0; i < table->NumEntries; ++i) {
            const auto& r = table->Table[i];
            if (r.InterfaceAndOperStatusFlags.HardwareInterface && r.OperStatus == IfOperStatusUp && r.Type != IF_TYPE_SOFTWARE_LOOPBACK) {
                t.rx += r.InOctets; t.tx += r.OutOctets; ++t.active;
            }
        }
        return t;
    };
    const Totals begin = sum(first); FreeMibTable(first);
    const auto t0 = std::chrono::steady_clock::now();
    std::this_thread::sleep_for(std::chrono::seconds(seconds));
    PMIB_IF_TABLE2 last = nullptr;
    if (GetIfTable2(&last) != NO_ERROR || !last) { err = "IF_TABLE_FAILED"; return Json(); }
    const Totals end = sum(last); FreeMibTable(last);
    const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (end.rx < begin.rx || end.tx < begin.tx || elapsed <= 0) { err = "COUNTER_RESET"; return Json(); }
    const ULONG64 rx = end.rx - begin.rx, tx = end.tx - begin.tx;
    Json out = Json::object(); out.set("kind", "observed_interface_throughput");
    out.set("durationSec", elapsed); out.set("downloadMbps", (static_cast<double>(rx) * 8.0) / (elapsed * 1000000.0));
    out.set("uploadMbps", (static_cast<double>(tx) * 8.0) / (elapsed * 1000000.0));
    out.set("downloadBytes", static_cast<unsigned long long>(rx)); out.set("uploadBytes", static_cast<unsigned long long>(tx));
    out.set("activeInterfacesStart", begin.active); out.set("activeInterfacesEnd", end.active);
    out.set("method", "passive_if_table_counters");
    out.set("note", "Measures traffic observed on all active physical interfaces. Start a trusted download/upload during the measurement window. This does not generate traffic or measure the ISP maximum by itself.");
    return out;
}

Json Net_MonitorSnapshot() {
    Json out=Json::object();
    WSADATA wsa{}; if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) { out.set("error", "WSA_FAILED"); return out; }
    struct WsaCleanup { ~WsaCleanup() { WSACleanup(); } } cleanup;
    PMIB_IF_TABLE2 table=nullptr;
    const NETIO_STATUS status=GetIfTable2(&table);
    if(status!=NO_ERROR || !table) { out.set("error", "IF_TABLE_FAILED"); out.set("win32Error", static_cast<unsigned>(status)); return out; }
    ULONG64 rx=0, tx=0; unsigned active=0; const ULONGLONG now=GetTickCount64(); double elapsed=0;
    {
        std::lock_guard<std::mutex> lock(g_monitorMutex);
        std::map<NET_IFINDEX, CounterSample> current;
        for(ULONG i=0;i<table->NumEntries;++i) {
            const auto& row=table->Table[i];
            if(row.InterfaceAndOperStatusFlags.HardwareInterface==0 || row.OperStatus!=IfOperStatusUp || row.Type==IF_TYPE_SOFTWARE_LOOPBACK) continue;
            ++active; rx += row.InOctets; tx += row.OutOctets;
            CounterSample c{row.InOctets,row.OutOctets,now}; current[row.InterfaceIndex]=c;
            auto old=g_lastCounters.find(row.InterfaceIndex);
            if(old!=g_lastCounters.end() && now>old->second.tick) {
                const double sec=(now-old->second.tick)/1000.0; elapsed=std::max(elapsed,sec);
            }
        }
        if(elapsed>0) {
            ULONG64 din=0,dout=0;
            for(const auto& kv:current) { auto it=g_lastCounters.find(kv.first); if(it!=g_lastCounters.end() && kv.second.inBytes>=it->second.inBytes && kv.second.outBytes>=it->second.outBytes) { din+=kv.second.inBytes-it->second.inBytes; dout+=kv.second.outBytes-it->second.outBytes; } }
            out.set("downloadMbps", (din*8.0)/(elapsed*1000000.0)); out.set("uploadMbps", (dout*8.0)/(elapsed*1000000.0)); out.set("rateReady", true);
        } else { out.set("downloadMbps", 0.0); out.set("uploadMbps", 0.0); out.set("rateReady", false); }
        g_lastCounters.swap(current);
    }
    FreeMibTable(table);
    out.set("activeInterfaces", active); out.set("rxBytes", rx); out.set("txBytes", tx); out.set("sampleTime", static_cast<unsigned long long>(now));
    ULONG err=NO_ERROR; const auto adapters=EnumAdapters(err); Json gateways=Json::array();
    for(const auto& a:adapters) if(a.up) for(const auto& g:a.gateways) { if(!IsIpv4(g)) continue; gateways.push(GatewayProbe(g)); if(gateways.size()>=3) break; }
    out.set("gateways", gateways); if(err!=NO_ERROR) out.set("adapterError", static_cast<unsigned>(err));
    out.set("note", "Interface byte-counter rates are deltas between samples; first sample initializes counters. ICMP gateway probes may be filtered by the router.");
    return out;
}

} // namespace bc
