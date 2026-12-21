#pragma once
#include "util.hpp"
namespace bc {
void Telemetry_Init();          // call once (creates PDH queries, enumerates GPUs)
void Telemetry_Shutdown();      // release PDH resources before process exit
Json Telemetry_Snapshot();      // cheap; call at ~1 Hz
Json Ping_Run(int preset);      // blocking ICMP probe (run on a worker thread). preset: 0=1.1.1.1 1=8.8.8.8 2=9.9.9.9
} // namespace bc
