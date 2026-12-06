#pragma once
#include "util.hpp"

namespace bc {
// Public API of the transactional tweak engine. All commands take allowlisted tweak IDs only.
Json Tweaks_List();                                   // catalog + live state of every tweak
Json Tweaks_Preview(const std::string& id, std::string& err);   // dry-run: current -> target per operation
Json Tweaks_Apply(const std::string& id, std::string& err);     // snapshot -> apply -> verify (auto-rollback on failure)
Json Tweaks_Revert(const std::string& id, std::string& err);    // restore the latest applied transaction
Json Tweaks_RevertAll();
Json Tweaks_History();
Json Tweaks_ExportBackup(std::string& err);                  // write a self-checking backup of all transactions to %LOCALAPPDATA%\BLACK_CORE\exports
int  Tweaks_RecoverPending();                         // startup + manual retry: roll back half-finished transactions; returns how many are still unresolved
} // namespace bc
