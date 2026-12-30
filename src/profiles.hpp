#pragma once
#include "util.hpp"
namespace bc {
// Gaming profiles are named bundles of catalog tweaks (FiveM, Valorant). They add NO new registry access:
// every member is applied/reverted through the transactional tweak engine, one transaction per tweak.
Json Profile_List();
Json Profile_Preview(const std::string& id, bool includeOptional, std::string& err);
Json Profile_Apply(const std::string& id, bool includeOptional, std::string& err);
// only != nullptr: revert just these member tweaks (used by auto-switch).
Json Profile_Revert(const std::string& id, std::string& err, const std::vector<std::string>* only = nullptr);
// Per-profile backup / restore (files: exports\\profile-backup-<id>-<unix ms>.json). Restore replays states through the transactional engine,
// only for the profile's own member tweaks, after a safety backup of the current state.
Json Profile_Backup(const std::string& id, std::string& err);
Json Profile_BackupList(const std::string& id, std::string& err);
Json Profile_Restore(const std::string& id, const std::string& name, std::string& err);
} // namespace bc
