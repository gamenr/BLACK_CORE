// Portable unit tests for dnsproto.hpp. Build with C++20; no Windows APIs required.
#include "../src/dnsproto.hpp"
#include <cassert>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <vector>

static std::vector<uint8_t> MakeAResponse() {
    return {
        0x12,0x34, 0x81,0x80, 0x00,0x01, 0x00,0x01, 0x00,0x00, 0x00,0x00,
        0x03,'w','w','w', 0x07,'e','x','a','m','p','l','e', 0x03,'c','o','m',0x00,
        0x00,0x01, 0x00,0x01,
        0xC0,0x0C, 0x00,0x01, 0x00,0x01, 0x00,0x00,0x00,0x3C, 0x00,0x04, 1,2,3,4
    };
}

int main() {
    assert(bc::ValidHostname("www.example.com"));
    assert(!bc::ValidHostname("www..example.com"));
    assert(!bc::ValidHostname("-"));
    assert(!bc::ValidHostname("bad-.example"));
    assert(!bc::ValidHostname("bad.-example"));
    assert(bc::ValidHostname("valid-name.example"));

    const auto query = bc::BuildDnsQuery(0x1234, "www.example.com");
    assert(!query.empty());
    assert(query[0] == 0x12 && query[1] == 0x34);

    auto response = MakeAResponse();
    assert(bc::DnsSuccess(bc::ParseDnsReply(response.data(), response.size(), 0x1234, "WWW.example.com")));
    assert(!bc::DnsSuccess(bc::ParseDnsReply(response.data(), response.size(), 0x9999, "www.example.com")));
    assert(!bc::DnsSuccess(bc::ParseDnsReply(response.data(), response.size(), 0x1234, "www.other.com")));

    auto malformed = response;
    malformed[4] = 0; malformed[5] = 2; // multiple questions are not accepted
    assert(!bc::DnsSuccess(bc::ParseDnsReply(malformed.data(), malformed.size(), 0x1234, "www.example.com")));

    malformed = response;
    malformed[2] = 0x83; malformed[3] = 0x80; // truncated response
    assert(!bc::DnsSuccess(bc::ParseDnsReply(malformed.data(), malformed.size(), 0x1234, "www.example.com")));

    malformed = response;
    malformed.pop_back(); // truncated RDATA
    assert(!bc::DnsSuccess(bc::ParseDnsReply(malformed.data(), malformed.size(), 0x1234, "www.example.com")));

    const auto summary = bc::SummarizeLatencies({10.0, 30.0, 20.0}, 3);
    assert(std::fabs(summary.getNumber("minMs") - 10.0) < 0.001);
    assert(std::fabs(summary.getNumber("maxMs") - 30.0) < 0.001);
    assert(std::fabs(summary.getNumber("medianMs") - 20.0) < 0.001);
    assert(std::fabs(summary.getNumber("avgMs") - 20.0) < 0.001);
    assert(std::fabs(summary.getNumber("jitterMs") - 15.0) < 0.001);

    std::cout << "dnsproto tests passed\n";
    return 0;
}
