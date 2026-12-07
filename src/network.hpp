#pragma once
#include "util.hpp"
namespace bc {
// Read-only network diagnostics + DNS benchmark. Nothing here changes adapter, DNS or TCP/IP settings.
Json Net_Diagnostics();          // adapters (speed/MTU/DNS/DHCP), TCP/IP registry values, adapter driver keywords + findings
Json Net_DnsBenchmark();         // blocking (~10-20 s): run from a worker thread. Public resolvers + the system's configured servers
Json Net_MonitorSnapshot();      // one read-only sample: gateway ICMP + interface byte-counter deltas; call from a worker thread
} // namespace bc
