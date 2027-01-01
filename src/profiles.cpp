#include "profiles.hpp"
#include "tweaks.hpp"
#include "profilestate.hpp"
#include "profilebackup.hpp"
#include <chrono>
#include <algorithm>
#include <vector>
#include <mutex>

namespace bc {
namespace {
struct Member { const char* tweak; bool optional; };
struct Profile {
    const char* id; const char* name; std::vector<Member> members; std::vector<const char*> notes;
    const wchar_t* detectFolder; bool detectProgramData;     // best-effort install detection
    const wchar_t* detectRel;
};
const std::vector<Profile>& Profiles() {
    static const std::vector<Profile> p = {
        { "fivem", "FiveM Legacy",
          { { "game_mode", false }, { "gamedvr_user", false }, { "windowed_opt", true }, { "hags", true } },
          { "HAGS_MAY_HELP_OR_HURT", "REBOOT_FOR_HAGS", "NO_GAME_FILES_TOUCHED" }, L"FiveM\\FiveM.exe", false, nullptr },
        { "valorant", "Valorant",
          { { "game_mode", false }, { "gamedvr_user", false }, { "windowed_opt", true } },
          { "VANGUARD_UNTOUCHED", "NO_GAME_FILES_TOUCHED" }, nullptr, true, L"Riot Games\\Metadata\\valorant.live" },
    };
    return p;
}
const Profile* Find(const std::string& id) { for (const auto& p : Profiles()) if (id == p.id) return &p; return nullptr; }

std::wstring Known(REFKNOWNFOLDERID id) {
    wchar_t* p = nullptr; std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) r = p;
    if (p) CoTaskMemFree(p);
    return r;
}
// "yes" / "no": best-effort file check. A "no" does not prove the game is absent (custom install path).
const char* Detect(const Profile& p) {
    std::wstring base = p.detectProgramData ? Known(FOLDERID_ProgramData) : Known(FOLDERID_LocalAppData);
    const wchar_t* rel = p.detectProgramData ? p.detectRel : p.detectFolder; if (base.empty() || !rel) return "unknown";
    return GetFileAttributesW((base + L"\\" + rel).c_str()) != INVALID_FILE_ATTRIBUTES ? "yes" : "no";
}
const Json* FindTweak(const Json& list, const std::string& id) {
    const Json* arr = list.find("tweaks"); if (!arr) return nullptr;
    for (size_t i = 0; i < arr->size(); ++i) if (arr->at(i).getString("id") == id) return &arr->at(i);
    return nullptr;
}

// Ownership state lives next to the transaction history. A damaged file is set aside (never trusted, never deleted).
std::mutex g_stateMx;
std::wstring StatePath() { return DataDir() + L"\\profiles.json"; }
ProfileState LoadState() {
    ProfileState st; std::string text;
    if (!ReadFileText(StatePath(), text)) return st;                    // no file yet: nothing tracked (legacy behaviour per profile)
    Json d;
    if (Json::parse(text, d, 1u << 20) && ProfileState::FromJson(d, st)) return st;
    MoveFileExW(StatePath().c_str(), (StatePath() + L".corrupt").c_str(), MOVEFILE_REPLACE_EXISTING);
    Log("profiles_state_corrupt", "set aside as profiles.json.corrupt");
    return ProfileState();
}
bool SaveState(const ProfileState& st) { return WriteFileAtomic(StatePath(), st.ToJson().dump()); }
bool IsApplied(const Json& list, const std::string& id) { const Json* t = FindTweak(list, id); return t && t->getBool("applied"); }
}

Json Profile_List() {
    Json out = Json::object(), arr = Json::array(); const Json list = Tweaks_List();
    for (const auto& p : Profiles()) {
        Json o = Json::object(); o.set("id", p.id); o.set("name", p.name); o.set("detected", Detect(p));
        Json ms = Json::array(); int applied = 0, total = 0;
        for (const auto& m : p.members) {
            Json x = Json::object(); x.set("tweak", m.tweak); x.set("optional", m.optional);
            if (const Json* t = FindTweak(list, m.tweak)) { x.set("applied", t->getBool("applied")); x.set("available", t->getBool("available")); x.set("reason", t->getString("reason")); x.set("risk", t->getNumber("risk")); x.set("reboot", t->getBool("reboot")); x.set("revertable", t->getBool("revertable")); if (t->getBool("applied")) ++applied; }
            ++total; ms.push(x);
        }
        Json notes = Json::array(); for (const char* n : p.notes) notes.push(Json(n));
        o.set("members", ms); o.set("notes", notes); o.set("appliedCount", applied); o.set("totalCount", total);
        arr.push(o);
    }
    out.set("profiles", arr); return out;
}

Json Profile_Preview(const std::string& id, bool includeOptional, std::string& err) {
    const Profile* p = Find(id); if (!p) { err = "UNKNOWN_PROFILE"; return Json(); }
    Json out = Json::object(), arr = Json::array();
    for (const auto& m : p->members) { if (m.optional && !includeOptional) continue; std::string e; Json pv = Tweaks_Preview(m.tweak, e); if (e.empty()) arr.push(pv); }
    out.set("id", id); out.set("tweaks", arr); return out;
}

Json Profile_Apply(const std::string& id, bool includeOptional, std::string& err) {
    const Profile* p = Find(id); if (!p) { err = "UNKNOWN_PROFILE"; return Json(); }
    std::lock_guard<std::mutex> lk(g_stateMx);
    ProfileState st = LoadState(); st.Track(id);                       // from now on this profile's changes are tracked
    Json out = Json::object(), results = Json::array(); bool reboot = false, stopped = false; int ok = 0, failed = 0;
    for (const auto& m : p->members) {
        if (m.optional && !includeOptional) continue;
        Json r = Json::object(); r.set("tweak", m.tweak);
        if (stopped) { r.set("result", "skipped_after_rollback_failure"); results.push(r); continue; }
        std::string e; Json d = Tweaks_Apply(m.tweak, e);
        if (e.empty()) { r.set("result", "applied"); r.set("ownership", "profile"); st.Claim(id, m.tweak); ++ok; if (d.getBool("reboot")) reboot = true; }
        else if (e == "ALREADY_APPLIED") {
            r.set("result", "already_applied");
            switch (ClassifyAlreadyApplied(st, id, m.tweak)) {
                case AlreadyOwner::ThisProfile:      r.set("ownership", "profile"); break;
                case AlreadyOwner::SharedWithOther:  st.Claim(id, m.tweak); r.set("ownership", "shared"); break;   // another profile needs it too
                case AlreadyOwner::User:             r.set("ownership", "user"); break;                            // left alone on revert
            }
        }
        else { r.set("result", e); ++failed; if (e == "ROLLBACK_FAILED" || e == "ROLLBACK_PENDING") stopped = true; }   // never stack changes on an unresolved rollback
        results.push(r);
    }
    if (!SaveState(st)) { Log("profiles_state_write_failed", id); out.set("warning", "PROFILE_STATE_NOT_SAVED"); }
    out.set("id", id); out.set("results", results); out.set("ok", ok); out.set("failed", failed); out.set("reboot", reboot);
    Log("profile_applied", id); return out;
}

Json Profile_Revert(const std::string& id, std::string& err, const std::vector<std::string>* only) {
    const Profile* p = Find(id); if (!p) { err = "UNKNOWN_PROFILE"; return Json(); }
    std::lock_guard<std::mutex> lk(g_stateMx);
    ProfileState st = LoadState(); const Json list = Tweaks_List();
    Json out = Json::object(), results = Json::array(); int ok = 0, failed = 0, kept = 0; bool reboot = false;
    for (const auto& m : p->members) {
        if (only && std::find(only->begin(), only->end(), m.tweak) == only->end()) continue;
        Json r = Json::object(); r.set("tweak", m.tweak);
        const RevertAction act = PlanRevert(st, id, m.tweak, IsApplied(list, m.tweak));
        if (act == RevertAction::KeepShared)          { st.Release(id, m.tweak); r.set("result", "kept_shared"); ++kept; }              // another profile still needs it
        else if (act == RevertAction::KeepUserApplied) { r.set("result", "kept_user_applied"); ++kept; }                                // you applied it yourself
        else if (act == RevertAction::NothingToRevert) { st.Release(id, m.tweak); r.set("result", "nothing_to_revert"); }
        else {                                                                                                                            // Revert, or Legacy (profile applied before tracking existed)
            std::string e; Json d = Tweaks_Revert(m.tweak, e);
            if (e.empty()) { r.set("result", "reverted"); ++ok; st.Release(id, m.tweak); if (d.getBool("reboot")) reboot = true; }
            else if (e == "NOTHING_TO_REVERT") { r.set("result", "nothing_to_revert"); st.Release(id, m.tweak); }
            else { r.set("result", e); ++failed; }                                                                                        // claim kept so a retry still knows it is ours
            if (act == RevertAction::Legacy) r.set("legacy", true);
        }
        results.push(r);
    }
    if (st.Tracked(id) && !SaveState(st)) { Log("profiles_state_write_failed", id); out.set("warning", "PROFILE_STATE_NOT_SAVED"); }
    out.set("id", id); out.set("results", results); out.set("ok", ok); out.set("failed", failed); out.set("kept", kept); out.set("reboot", reboot);
    Log("profile_reverted", id); return out;
}

namespace {
std::vector<std::string> MemberIds(const Profile& p) { std::vector<std::string> v; for (const auto& m : p.members) v.push_back(m.tweak); return v; }
// caller holds g_stateMx
bool WriteProfileBackup(const Profile& p, const std::string& id, const ProfileState& st, const Json& list, std::string& nameOut) {
    ProfileBackupDoc d; d.profile = id; d.created = static_cast<long long>(std::time(nullptr)); d.tracked = st.Tracked(id);
    for (const auto& m : p.members) { const Json* t = FindTweak(list, m.tweak); d.states.emplace_back(m.tweak, t && t->getBool("applied")); }
    auto it = st.held.find(id); if (it != st.held.end()) d.held = it->second;
    const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    nameOut = "profile-backup-" + id + "-" + std::to_string(ms) + ".json";
    if (!ValidProfileBackupName(nameOut)) return false;
    return WriteFileAtomic(SubDir(L"exports") + L"\\" + Widen(nameOut), BuildProfileBackup(d));
}
bool ReadProfileBackupFile(const std::string& name, std::string& text, std::string& err) {
    const std::wstring path = SubDir(L"exports") + L"\\" + Widen(name); WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) { err = "BACKUP_NOT_FOUND"; return false; }
    if (fa.nFileSizeHigh != 0 || fa.nFileSizeLow > (1u << 20)) { err = "BACKUP_TOO_LARGE"; return false; }
    if (!ReadFileText(path, text)) { err = "BACKUP_READ_FAILED"; return false; }
    return true;
}
}

Json Profile_Backup(const std::string& id, std::string& err) {
    const Profile* p = Find(id); if (!p) { err = "UNKNOWN_PROFILE"; return Json(); }
    std::lock_guard<std::mutex> lk(g_stateMx);
    const ProfileState st = LoadState(); const Json list = Tweaks_List(); std::string name;
    if (!WriteProfileBackup(*p, id, st, list, name)) { Log("profile_backup_failed", id); err = "BACKUP_WRITE_FAILED"; return Json(); }
    Log("profile_backup", name);
    Json o = Json::object(); o.set("name", name); o.set("profile", id); o.set("tweaks", static_cast<unsigned>(p->members.size())); return o;
}

Json Profile_BackupList(const std::string& id, std::string& err) {
    if (!Find(id)) { err = "UNKNOWN_PROFILE"; return Json(); }
    struct Item { long long ts; Json j; }; std::vector<Item> items;
    WIN32_FIND_DATAW fd{}; HANDLE h = FindFirstFileW((SubDir(L"exports") + L"\\profile-backup-*.json").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            const std::string n = Narrow(fd.cFileName); std::string owner; if (!ParseProfileBackupName(n, owner) || owner != id || items.size() >= 50) continue;
            Json o = Json::object(); o.set("name", n); std::string text, e; ProfileBackupDoc d;
            const bool ok = ReadProfileBackupFile(n, text, e) && ValidateProfileBackup(text, d, e) && d.profile == id;
            o.set("valid", ok); if (ok) { o.set("created", d.created); o.set("tweaks", static_cast<unsigned>(d.states.size())); } else o.set("error", e.empty() ? "BACKUP_WRONG_PROFILE" : e);
            items.push_back({ std::strtoll(n.c_str() + n.rfind('-') + 1, nullptr, 10), o });
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.ts > b.ts; });
    Json arr = Json::array(); for (const auto& it : items) arr.push(it.j);
    Json out = Json::object(); out.set("profile", id); out.set("backups", arr); return out;
}

Json Profile_Restore(const std::string& id, const std::string& name, std::string& err) {
    const Profile* p = Find(id); if (!p) { err = "UNKNOWN_PROFILE"; return Json(); }
    std::string owner; if (!ParseProfileBackupName(name, owner) || owner != id) { err = "BAD_NAME"; return Json(); }
    std::string text; if (!ReadProfileBackupFile(name, text, err)) return Json();
    ProfileBackupDoc doc; if (!ValidateProfileBackup(text, doc, err)) return Json();
    if (doc.profile != id) { err = "BACKUP_WRONG_PROFILE"; return Json(); }
    std::lock_guard<std::mutex> lk(g_stateMx);
    ProfileState st = LoadState(); const Json list = Tweaks_List(); const std::vector<std::string> members = MemberIds(*p);
    for (const auto& t : members) if (const Json* x = FindTweak(list, t)) if (x->getBool("pending")) { err = "ROLLBACK_PENDING"; return Json(); }   // never stack changes on an unresolved rollback
    std::string safety; if (!WriteProfileBackup(*p, id, st, list, safety)) { err = "SAFETY_BACKUP_FAILED"; return Json(); }   // restore point of the CURRENT state first
    std::vector<CurrentState> cur;
    if (const Json* arr = list.find("tweaks")) for (size_t i = 0; i < arr->size(); ++i) { const Json& t = arr->at(i); cur.push_back({ t.getString("id"), t.getBool("applied"), t.getBool("revertable") }); }
    const std::vector<PlanItem> plan = PlanProfileRestore(doc, members, cur, st);
    Json results = Json::array(); int ok = 0, failed = 0; bool reboot = false, stopped = false;
    for (const auto& it : plan) {
        Json r = Json::object(); r.set("tweak", it.id);
        if (it.action != "apply" && it.action != "revert") { r.set("result", it.action); results.push(r); continue; }
        if (stopped) { r.set("result", "skipped_after_rollback_failure"); results.push(r); continue; }
        std::string e; Json d = it.action == "apply" ? Tweaks_Apply(it.id, e) : Tweaks_Revert(it.id, e);
        if (e.empty()) { r.set("result", it.action == "apply" ? "applied" : "reverted"); ++ok; if (d.getBool("reboot")) reboot = true; }
        else if (e == "ALREADY_APPLIED" || e == "NOTHING_TO_REVERT") r.set("result", "already_in_state");
        else { r.set("result", e); ++failed; if (e == "ROLLBACK_FAILED" || e == "ROLLBACK_PENDING") stopped = true; }
        results.push(r);
    }
    Json out = Json::object();
    if (failed == 0 && !stopped) {
        RestoreOwnership(st, doc, members);
        if (!SaveState(st)) { Log("profiles_state_write_failed", id); out.set("warning", "PROFILE_STATE_NOT_SAVED"); }
    } else out.set("ownership", "unchanged_because_of_failures");     // partial restore: claims stay as they were, safety backup is available
    out.set("id", id); out.set("restoredFrom", name); out.set("safetyBackup", safety); out.set("results", results); out.set("ok", ok); out.set("failed", failed); out.set("reboot", reboot);
    Log("profile_restored", id + " <- " + name); return out;
}

} // namespace bc
