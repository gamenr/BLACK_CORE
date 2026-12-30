// Display refresh rate, startup apps, restore point, disk usage, reboot check. All commands start with "x".
#pragma once
#include "util.hpp"
#include <atomic>
namespace bc { Json Extras_Run(const std::string& cmd, const Json& args, const std::atomic<bool>& cancel, std::string& err); }
