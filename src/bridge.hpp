#pragma once
#include "util.hpp"
namespace bc {
// Synchronous commands added for the "develop further" roadmap. Returns false when `cmd` is not one of them.
// All arguments are validated here against allowlists / strict name checks; nothing from JS is used as a path or command line.
bool Bridge_Sync(const std::string& cmd, const Json& args, Json& data, std::string& err, bool& handled);
} // namespace bc
