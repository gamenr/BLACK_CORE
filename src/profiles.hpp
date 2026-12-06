#pragma once
#include "util.hpp"
namespace bc {
// Gaming profiles are named bundles of catalog tweaks (FiveM, Valorant). They add NO new registry access:
// every member is applied/reverted through the transactional tweak engine, one transaction per tweak.
Json Profile_List();
Json Profile_Preview(const std::string& id, bool includeOptional, std::string& err);
Json Profile_Apply(const std::string& id, bool includeOptional, std::string& err);
Json Profile_Revert(const std::string& id, std::string& err);
} // namespace bc
