// Per-profile backup / restore planning (portable, unit-tested).
// SECURITY (same rule as backuplogic.hpp): nothing inside a file is ever written to the registry. A profile backup only says
// WHICH of that profile's own member tweaks were on, plus which of them the profile owned. Restore replays those states through
// the normal transactional engine. Ids in the file that are not members of the profile are ignored, so an edited/imported
// file can never make a profile touch a tweak outside its definition.
// The checksum catches accidental damage; it is not a signature (a person who can edit the file can recompute it).
#pragma once
#include "json.hpp"
#include "txstore.hpp"
#include "profilestate.hpp"
#include "backuplogic.hpp"
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace bc {

inline bool ValidProfileId(const std::string& s) {
    if (s.empty() || s.size() > 64) return false;
    for (char c : s) if (!(isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_')) return false;
    return true;
}

struct ProfileBackupDoc {
    std::string profile; long long created = 0; bool tracked = false;
    std::vector<std::pair<std::string, bool>> states;   // member tweak id -> applied at backup time
    std::vector<std::string> held;                      // tweaks the profile owned (ProfileState claims)
};

inline std::string ProfileBackupChecksum(const std::string& profile, const Json& states, const Json& held) {
    return TxStore::checksum(profile + "|" + states.dump() + "|" + held.dump());
}

inline std::string BuildProfileBackup(const ProfileBackupDoc& d) {
    Json st = Json::array(), h = Json::array();
    for (const auto& s : d.states) { Json e = Json::object(); e.set("id", s.first); e.set("applied", s.second); st.push(e); }
    for (const auto& x : d.held) h.push(Json(x));
    Json o = Json::object(); o.set("format", "black_core_profile_backup"); o.set("version", 1); o.set("profile", d.profile);
    o.set("created", d.created); o.set("tracked", d.tracked); o.set("states", st); o.set("held", h);
    o.set("checksum", ProfileBackupChecksum(d.profile, st, h)); return o.dump();
}

inline bool ValidateProfileBackup(const std::string& text, ProfileBackupDoc& out, std::string& err) {
    Json d; if (!Json::parse(text, d, 1u << 20) || !d.isObject()) { err = "BACKUP_NOT_JSON"; return false; }
    if (d.getString("format") != "black_core_profile_backup") { err = "BACKUP_WRONG_FORMAT"; return false; }
    if (static_cast<int>(d.getNumber("version")) != 1) { err = "BACKUP_UNSUPPORTED_VERSION"; return false; }
    const std::string profile = d.getString("profile"); const Json* st = d.find("states"); const Json* h = d.find("held");
    if (!ValidProfileId(profile) || !st || !st->isArray() || !h || !h->isArray()) { err = "BACKUP_INCOMPLETE"; return false; }
    if (st->size() > 64 || h->size() > 64) { err = "BACKUP_BAD_STATE"; return false; }
    if (d.getString("checksum") != ProfileBackupChecksum(profile, *st, *h)) { err = "BACKUP_CHECKSUM_MISMATCH"; return false; }
    ProfileBackupDoc b; b.profile = profile; b.created = static_cast<long long>(d.getNumber("created")); b.tracked = d.getBool("tracked");
    for (size_t i = 0; i < st->size(); ++i) {
        const Json& e = st->at(i); const std::string id = e.getString("id");
        const Json* ap = e.find("applied");
        if (!ValidProfileId(id) || !ap || !ap->isBool()) { err = "BACKUP_BAD_STATE"; return false; }
        for (const auto& x : b.states) if (x.first == id) { err = "BACKUP_BAD_STATE"; return false; }   // duplicate id
        b.states.emplace_back(id, ap->asBool());
    }
    for (size_t i = 0; i < h->size(); ++i) { if (!h->at(i).isString() || !ValidProfileId(h->at(i).asString())) { err = "BACKUP_BAD_STATE"; return false; } b.held.push_back(h->at(i).asString()); }
    out = b; return true;
}

// Plan actions: apply | revert | none | keep_shared | skip_not_member | skip_unknown | skip_unrevertable
// members = tweak ids that belong to this profile; cur = live state of every catalog tweak; st = ownership of all profiles.
inline std::vector<PlanItem> PlanProfileRestore(const ProfileBackupDoc& b, const std::vector<std::string>& members, const std::vector<CurrentState>& cur, const ProfileState& st) {
    std::vector<PlanItem> plan;
    for (const auto& s : b.states) {
        if (std::find(members.begin(), members.end(), s.first) == members.end()) { plan.push_back({ s.first, "skip_not_member" }); continue; }
        const CurrentState* c = nullptr; for (const auto& x : cur) if (x.id == s.first) { c = &x; break; }
        if (!c) { plan.push_back({ s.first, "skip_unknown" }); continue; }
        if (s.second == c->applied) plan.push_back({ s.first, "none" });
        else if (s.second) plan.push_back({ s.first, "apply" });
        else if (st.HeldByOther(b.profile, s.first)) plan.push_back({ s.first, "keep_shared" });   // another profile still needs it
        else plan.push_back({ s.first, c->revertable ? "revert" : "skip_unrevertable" });
    }
    return plan;
}

// Ownership after restore: exactly the backed-up claims that are still members; untracked backup => profile becomes untracked.
inline void RestoreOwnership(ProfileState& st, const ProfileBackupDoc& b, const std::vector<std::string>& members) {
    if (!b.tracked) { st.held.erase(b.profile); return; }
    auto& v = st.held[b.profile]; v.clear();
    for (const auto& t : b.held) if (std::find(members.begin(), members.end(), t) != members.end() && std::find(v.begin(), v.end(), t) == v.end()) v.push_back(t);
}

// profile-backup-<profileId>-<digits>.json (profile id may itself contain '-': the LAST '-' separates the timestamp)
inline bool ParseProfileBackupName(const std::string& n, std::string& profile) {
    static const std::string pre = "profile-backup-", ext = ".json";
    if (n.size() < pre.size() + 4 + ext.size() || n.size() > 120 || n.rfind(pre, 0) != 0 || n.compare(n.size() - ext.size(), ext.size(), ext) != 0) return false;
    const std::string mid = n.substr(pre.size(), n.size() - pre.size() - ext.size()); const size_t dash = mid.rfind('-');
    if (dash == std::string::npos || dash == 0 || dash + 1 >= mid.size()) return false;
    for (size_t i = dash + 1; i < mid.size(); ++i) if (!isdigit(static_cast<unsigned char>(mid[i]))) return false;
    profile = mid.substr(0, dash); return ValidProfileId(profile);
}
inline bool ValidProfileBackupName(const std::string& n) { std::string p; return ParseProfileBackupName(n, p); }

} // namespace bc
