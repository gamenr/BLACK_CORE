#pragma once
#include "util.hpp"
namespace bc {
// Read-only network diagnostics + DNS benchmark. Nothing here changes adapter, DNS or TCP/IP settings.
Json Net_Diagnostics();          // adapters (speed/MTU/DNS/DHCP), TCP/IP registry values, adapter driver keywords + findings
Json Net_DnsBenchmark();         // blocking (~10-20 s): run from a worker thread. Public resolvers + the system's configured servers
Json Net_MonitorSnapshot();          // one read-only sample: gateway ICMP + interface byte-counter deltas; call from a worker thread
Json Net_ThroughputObserve(unsigned seconds, std::string& err); // passive measured interface throughput during user-generated traffic
Json Net_ConfigSnapshot();       // current editable network settings + support/readiness flags
Json Net_ApplyConfig(const Json& args, std::string& err); // validated DNS / IPv4 MTU / TCP auto-tuning change with restore point
Json Net_RestoreConfig(const Json& args, std::string& err); // restore last saved network restore point
Json Net_FivemQosStatus();       // read-only: FiveM executables discovered from files/processes + state of their QoS policies
Json Net_FivemQosApply(const Json& args, std::string& err);   // DSCP policy per discovered FiveM exe (any game build); restore point + verify + rollback
Json Net_FivemQosRestore(std::string& err);                   // remove only the policies BLACK//CORE created
Json Net_PathMtu(const Json& args, std::string& err); // DF probe; reports inconclusive rather than guessing on filtered ICMP
} // namespace bc
