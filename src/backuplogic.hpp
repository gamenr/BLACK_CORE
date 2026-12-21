// Backup file validation + restore planning (portable, unit-tested).
// SECURITY: nothing inside an imported file is ever written to the registry. A backup only says WHICH catalog tweaks
// were on; restoring replays those states through the normal transactional engine (snapshot -> apply -> verify).
#pragma once
#include "json.hpp"
#include "txstore.hpp"
#include <string>
#include <vector>
#include <utility>
#include <algorithm>
#include <cctype>

namespace bc {

struct BackupDoc { long long created = 0; size_t txCount = 0; std::vector<std::pair<std::string, bool>> states; };

inline bool ValidateBackup(const std::string& text, BackupDoc& out, std::string& err) {
    Json d; if (!Json::parse(text, d, 16u << 20) || !d.isObject()) { err = "BACKUP_NOT_JSON"; return false; }
    if (d.getString("format") != "black_core_backup") { err = "BACKUP_WRONG_FORMAT"; return false; }
    const Json* version = d.find("version");
    if (!version || !version->isNumber() || version->asNumber() != 1.0) { err = "BACKUP_UNSUPPORTED_VERSION"; return false; }
    const Json* txs = d.find("txs"); const Json* st = d.find("states");
    if (!txs || !txs->isArray() || !st || !st->isArray()) { err = "BACKUP_INCOMPLETE"; return false; }
    if (d.getString("checksum") != TxStore::checksum(txs->dump())) { err = "BACKUP_CHECKSUM_MISMATCH"; return false; }
    if (st->size() > 256) { err = "BACKUP_BAD_STATE"; return false; }
    BackupDoc b; b.created = static_cast<long long>(d.getNumber("created")); b.txCount = txs->size();
    for (size_t i = 0; i < st->size(); ++i) {
        const Json& e = st->at(i); const std::string id = e.getString("id");
        const Json* applied = e.find("applied");
        if (!e.isObject() || id.empty() || id.size() > 64 || !applied || !applied->isBool()) { err = "BACKUP_BAD_STATE"; return false; }
        for (unsigned char c : id) if (!(std::isalnum(c) || c == '_' || c == '-')) { err = "BACKUP_BAD_STATE"; return false; }
        for (const auto& prior : b.states) if (prior.first == id) { err = "BACKUP_DUPLICATE_STATE"; return false; }
        b.states.emplace_back(id, applied->asBool());
    }
    out = b; return true;
}

struct PlanItem { std::string id; std::string action; };   // apply | revert | none | skip_unknown | skip_unrevertable

// current: id -> {applied, revertable}. known = ids of this build's catalog (unknown ids are skipped, never invented).
struct CurrentState { std::string id; bool applied; bool revertable; };

inline std::vector<PlanItem> PlanRestore(const BackupDoc& b, const std::vector<CurrentState>& cur) {
    std::vector<PlanItem> plan;
    for (const auto& s : b.states) {
        const CurrentState* c = nullptr; for (const auto& x : cur) if (x.id == s.first) { c = &x; break; }
        if (!c) { plan.push_back({ s.first, "skip_unknown" }); continue; }
        if (s.second == c->applied) plan.push_back({ s.first, "none" });
        else if (s.second) plan.push_back({ s.first, "apply" });
        else plan.push_back({ s.first, c->revertable ? "revert" : "skip_unrevertable" });
    }
    return plan;
}

// File names allowed to come from JavaScript: a plain name, no separators, our own prefix + extension.
inline bool ValidExportName(const std::string& n) {
    if (n.size() < 20 || n.size() > 80) return false;
    if (n.rfind("history-export-", 0) != 0) return false;
    if (n.size() < 5 || n.compare(n.size() - 5, 5, ".json") != 0) return false;
    for (char c : n) if (!(isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.')) return false;
    return n.find("..") == std::string::npos;
}
inline bool ValidCaptureName(const std::string& n) {
    if (n.empty() || n.size() > 100) return false;
    const bool ok = (n.size() > 4 && (n.compare(n.size() - 4, 4, ".csv") == 0 || n.compare(n.size() - 4, 4, ".txt") == 0));
    if (!ok) return false;
    for (char c : n) if (!(isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.' || c == ' ' || c == '(' || c == ')')) return false;
    return n.find("..") == std::string::npos && n[0] != '.';
}

} // namespace bc
