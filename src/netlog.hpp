// Ping history while a supported game runs: gateway vs. internet, one sample per 5 s, last hour, in memory only.
#pragma once
#include "util.hpp"
namespace bc {
void NetLog_Start();
void NetLog_Stop();
Json NetLog_History();
}
