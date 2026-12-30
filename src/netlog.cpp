#include "netlog.hpp"
#include "autoswitchlogic.hpp"
#include <winsock2.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <tlhelp32.h>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <deque>
#include <mutex>
#include <thread>

namespace bc {
namespace {
constexpr IPAddr kInternet = 0x01010101;   // 1.1.1.1 (not the game server)
struct Sample { long long t; int gw, net; };   // ms; -1 = no reply
std::mutex g_mx;
std::condition_variable g_cv;
std::deque<Sample> g_samples;
std::thread g_thread;
bool g_stop = false;

bool GameRunning() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W e{}; e.dwSize = sizeof e; bool found = false;
    for (BOOL more = Process32FirstW(snap, &e); more && !found; more = Process32NextW(snap, &e)) found = !GameProfileForExe(e.szExeFile).empty();
    CloseHandle(snap); return found;
}
int Ping(HANDLE icmp, IPAddr to) {
    char data[32]{}; unsigned char reply[sizeof(ICMP_ECHO_REPLY) + sizeof data + 8]{};
    if (!IcmpSendEcho(icmp, to, data, sizeof data, nullptr, reply, sizeof reply, 1000)) return -1;
    const auto* r = reinterpret_cast<const ICMP_ECHO_REPLY*>(reply);
    return r->Status == IP_SUCCESS ? static_cast<int>(r->RoundTripTime) : -1;
}
void Run() {
    HANDLE icmp = IcmpCreateFile();
    if (icmp == INVALID_HANDLE_VALUE) { Log("netlog_icmp_failed"); return; }
    std::unique_lock<std::mutex> lk(g_mx);
    while (!g_cv.wait_for(lk, std::chrono::seconds(5), [] { return g_stop; })) {
        lk.unlock();
        Sample s{ static_cast<long long>(std::time(nullptr)), -1, -1 };
        const bool playing = GameRunning();
        if (playing) {
            MIB_IPFORWARDROW route{};
            if (GetBestRoute(kInternet, 0, &route) == NO_ERROR && route.dwForwardNextHop) s.gw = Ping(icmp, route.dwForwardNextHop);
            s.net = Ping(icmp, kInternet);
        }
        lk.lock();
        if (playing) { g_samples.push_back(s); if (g_samples.size() > 720) g_samples.pop_front(); }
    }
    IcmpCloseHandle(icmp);
}
}
void NetLog_Start() { if (!g_thread.joinable()) g_thread = std::thread(Run); }
void NetLog_Stop() {
    { std::lock_guard<std::mutex> lk(g_mx); g_stop = true; }
    g_cv.notify_all(); if (g_thread.joinable()) g_thread.join();
}
Json NetLog_History() {
    std::lock_guard<std::mutex> lk(g_mx);
    Json out = Json::object(), arr = Json::array();
    for (const auto& s : g_samples) { Json o = Json::object(); o.set("t", s.t); o.set("gw", s.gw); o.set("net", s.net); arr.push(o); }
    out.set("samples", arr); return out;
}
} // namespace bc
