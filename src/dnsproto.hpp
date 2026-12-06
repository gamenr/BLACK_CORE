// Minimal DNS (RFC 1035) query builder / response checker + latency summary. Portable, unit-tested.
#pragma once
#include "json.hpp"
#include <string>
#include <vector>
#include <algorithm>
#include <cstdint>

namespace bc {

inline bool ValidHostname(const std::string& h) {
    if (h.empty() || h.size() > 253) return false;
    size_t label = 0;
    for (char c : h) {
        if (c == '.') { if (label == 0) return false; label = 0; continue; }
        if (!(isalnum(static_cast<unsigned char>(c)) || c == '-')) return false;
        if (++label > 63) return false;
    }
    return label > 0;
}

// A-record query, recursion desired. Returns empty vector on invalid name.
inline std::vector<uint8_t> BuildDnsQuery(uint16_t id, const std::string& host) {
    std::vector<uint8_t> q; if (!ValidHostname(host)) return q;
    q.push_back(static_cast<uint8_t>(id >> 8)); q.push_back(static_cast<uint8_t>(id));
    q.push_back(0x01); q.push_back(0x00);          // flags: RD
    q.push_back(0); q.push_back(1);                // QDCOUNT
    for (int i = 0; i < 6; ++i) q.push_back(0);    // AN/NS/AR = 0
    size_t p = 0;
    while (p <= host.size()) {
        size_t e = host.find('.', p); if (e == std::string::npos) e = host.size();
        q.push_back(static_cast<uint8_t>(e - p)); for (size_t i = p; i < e; ++i) q.push_back(static_cast<uint8_t>(host[i]));
        p = e + 1;
    }
    q.push_back(0); q.push_back(0); q.push_back(1); q.push_back(0); q.push_back(1);   // QTYPE A, QCLASS IN
    return q;
}

struct DnsReply { bool valid = false; int rcode = -1; int answers = 0; };
inline DnsReply ParseDnsReply(const uint8_t* b, size_t n, uint16_t expectId) {
    DnsReply r; if (n < 12) return r;
    if (static_cast<uint16_t>((b[0] << 8) | b[1]) != expectId) return r;   // not our answer
    if (!(b[2] & 0x80)) return r;                                          // QR must be 1 (response)
    r.rcode = b[3] & 0x0F; r.answers = (b[6] << 8) | b[7]; r.valid = true; return r;
}
inline bool DnsSuccess(const DnsReply& r) { return r.valid && r.rcode == 0 && r.answers > 0; }

// Summary of repeated lookups: loss + median/min/max/jitter. `ms` = successful lookups only.
inline Json SummarizeLatencies(std::vector<double> ms, int sent) {
    Json o = Json::object(); const int ok = static_cast<int>(ms.size());
    o.set("sent", sent); o.set("ok", ok); o.set("lossPct", sent > 0 ? 100.0 * (sent - ok) / sent : 100.0);
    if (!ms.empty()) {
        std::sort(ms.begin(), ms.end());
        o.set("minMs", ms.front()); o.set("maxMs", ms.back());
        o.set("medianMs", ms.size() % 2 ? ms[ms.size() / 2] : (ms[ms.size() / 2 - 1] + ms[ms.size() / 2]) / 2);
        o.set("jitterMs", ms.back() - ms.front());
    }
    return o;
}

} // namespace bc
