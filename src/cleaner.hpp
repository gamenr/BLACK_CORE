// Junk cleaner: fixed allow-listed folders only. Deletion is permanent.
#pragma once
#include "util.hpp"
#include <atomic>
namespace bc {
// ids: comma-separated category ids. remove=false only measures.
Json Cleaner_Run(const std::string& ids, bool remove, const std::atomic<bool>& cancel);
}
