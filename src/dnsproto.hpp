// Minimal DNS (RFC 1035) query builder / response checker + latency summary. Portable, unit-tested.
#pragma once
#include "json.hpp"
#include <string>
#include <vector>
#include <algorithm>
#include <cstdint>
#include <cctype>
#include <cmath>

namespace bc {

inline bool ValidHostname(const std::string& h) {
    if (h.empty() || h.size() > 253) return false;
    size_t label = 0;
    bool previousHyphen = false;
    for (unsigned char c : h) {
        if (c == '.') {
            if (label == 0 || previousHyphen) return false;
            label = 0;
            previousHyphen = false;
            continue;
        }
        const bool alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        if (!alnum && c != '-') return false;
        if (label == 0 && c == '-') return false;
        if (++label > 63) return false;
        previousHyphen = c == '-';
    }
    return label > 0 && !previousHyphen;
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

// Decode a DNS name, following compression pointers with bounds and loop protection.
inline bool ReadDnsName(const uint8_t* b, size_t n, size_t& pos, std::string& out) {
    out.clear();
    size_t cur = pos;
    bool jumped = false;
    size_t resume = pos;
    unsigned jumps = 0;
    for (;;) {
        if (cur >= n) return false;
        const uint8_t len = b[cur];
        if ((len & 0xC0) == 0xC0) {
            if (cur + 1 >= n || ++jumps > 16) return false;
            const size_t ptr = (static_cast<size_t>(len & 0x3F) << 8) | b[cur + 1];
            if (ptr >= n) return false;
            if (!jumped) resume = cur + 2;
            jumped = true; cur = ptr; continue;
        }
        if (len & 0xC0) return false; // reserved label encodings
        ++cur;
        if (len == 0) {
            pos = jumped ? resume : cur;
            return out.size() <= 253;
        }
        if (len > 63 || cur + len > n) return false;
        if (!out.empty()) out.push_back('.');
        if (out.size() + len > 253) return false;
        for (size_t i = 0; i < len; ++i) {
            unsigned char c = b[cur + i];
            out.push_back(static_cast<char>((c >= 'A' && c <= 'Z') ? c + ('a' - 'A') : c));
        }
        cur += len;
    }
}

inline bool SkipDnsRecord(const uint8_t* b, size_t n, size_t& pos) {
    std::string owner;
    if (!ReadDnsName(b, n, pos, owner)) return false;
    if (pos > n || n - pos < 10) return false; // TYPE, CLASS, TTL, RDLENGTH
    const size_t rdLength = (static_cast<size_t>(b[pos + 8]) << 8) | b[pos + 9];
    pos += 10;
    if (rdLength > n - pos) return false;
    pos += rdLength;
    return true;
}

// Validate the complete DNS response envelope and its echoed A/IN question.
inline DnsReply ParseDnsReply(const uint8_t* b, size_t n, uint16_t expectId, const std::string& expectedHost) {
    DnsReply r;
    if (!b || n < 12) return r;
    if (static_cast<uint16_t>((b[0] << 8) | b[1]) != expectId) return r;
    const uint16_t flags = static_cast<uint16_t>((b[2] << 8) | b[3]);
    if (!(flags & 0x8000) || (flags & 0x7800) != 0 || (flags & 0x0200)) return r; // QR, standard opcode, not truncated
    const unsigned qd = (static_cast<unsigned>(b[4]) << 8) | b[5];
    const unsigned an = (static_cast<unsigned>(b[6]) << 8) | b[7];
    const unsigned ns = (static_cast<unsigned>(b[8]) << 8) | b[9];
    const unsigned ar = (static_cast<unsigned>(b[10]) << 8) | b[11];
    if (qd != 1) return r;

    size_t pos = 12;
    std::string qname;
    if (!ReadDnsName(b, n, pos, qname) || pos > n || n - pos < 4) return r;
    std::string expected = expectedHost;
    for (char& c : expected) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    if (qname != expected || b[pos] != 0 || b[pos + 1] != 1 || b[pos + 2] != 0 || b[pos + 3] != 1) return r;
    pos += 4;

    for (unsigned i = 0; i < an; ++i) if (!SkipDnsRecord(b, n, pos)) return r;
    for (unsigned i = 0; i < ns; ++i) if (!SkipDnsRecord(b, n, pos)) return r;
    for (unsigned i = 0; i < ar; ++i) if (!SkipDnsRecord(b, n, pos)) return r;
    if (pos != n) return r;

    r.rcode = flags & 0x000F;
    r.answers = static_cast<int>(an);
    r.valid = true;
    return r;
}
inline bool DnsSuccess(const DnsReply& r) { return r.valid && r.rcode == 0 && r.answers > 0; }

// Summary of repeated lookups: loss + median/min/max and mean consecutive-sample jitter.
// Keep input order for jitter; sort a copy only for min/max/median.
inline Json SummarizeLatencies(std::vector<double> ms, int sent) {
    Json o = Json::object();
    const int ok = static_cast<int>(ms.size());
    o.set("sent", sent); o.set("ok", ok);
    o.set("lossPct", sent > 0 ? 100.0 * (sent - ok) / sent : 100.0);
    if (!ms.empty()) {
        double sum = 0.0, jitter = 0.0;
        for (size_t i = 0; i < ms.size(); ++i) {
            sum += ms[i];
            if (i) jitter += std::fabs(ms[i] - ms[i - 1]);
        }
        o.set("avgMs", sum / static_cast<double>(ms.size()));
        o.set("jitterMs", ms.size() > 1 ? jitter / static_cast<double>(ms.size() - 1) : 0.0);
        std::sort(ms.begin(), ms.end());
        o.set("minMs", ms.front()); o.set("maxMs", ms.back());
        o.set("medianMs", ms.size() % 2 ? ms[ms.size() / 2] : (ms[ms.size() / 2 - 1] + ms[ms.size() / 2]) / 2);
    }
    return o;
}

} // namespace bc
