#pragma once
#include "util.hpp"
#include <vector>
#include <string>

namespace bc {
// Public API of the transactional tweak engine. All commands take allowlisted tweak IDs only.
Json Tweaks_List();                                   // catalog + live state of every tweak
Json Tweaks_Preview(const std::string& id, std::string& err);   // dry-run: current -> target per operation
Json Tweaks_Apply(const std::string& id, std::string& err);     // snapshot -> apply -> verify (auto-rollback on failure)
Json Tweaks_Revert(const std::string& id, std::string& err);    // restore the latest applied transaction
Json Tweaks_RevertAll();
Json Tweaks_History();
Json Tweaks_ExportBackup(std::string& err);                  // write a self-checking backup of all transactions to %LOCALAPPDATA%\BLACK_CORE\exports
Json Tweaks_Catalog();                                // registry database: every value we touch, Windows default, source, ADMX mapping
Json Tweaks_PolicyCatalog();                          // Group Policy view: ADMX/ADML, registry observations and conflict detection
Json Tweaks_PolicyExport(std::string& err);             // export BLACK//CORE-owned policy states only
Json Tweaks_PolicyImport(const std::string& name, std::string& err); // import allowlisted policy states with safety backup
Json Tweaks_RecoveryStatus();                         // pending (half-finished) transactions with error + retry count
std::vector<std::string> Tweaks_AppliedIds();         // ids currently in effect (used to tag benchmark runs)
Json Backup_List();                                   // exported backups (validated) in %LOCALAPPDATA%\BLACK_CORE\exports
Json Backup_Inspect(const std::string& name, std::string& err);   // validate + dry-run plan against the current state
Json Backup_Restore(const std::string& name, std::string& err);   // safety export, then replay states through the transactional engine
int  Tweaks_RecoverPending();                         // startup + manual retry: roll back half-finished transactions; returns how many are still unresolved
} // namespace bc
