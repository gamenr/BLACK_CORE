#include "profiles.hpp"
#include "tweaks.hpp"
#include <vector>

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
        { "fivem", "FiveM",
          { { "game_mode", false }, { "gamedvr_user", false }, { "power_high", false }, { "windowed_opt", true }, { "hags", true } },
          { "HAGS_MAY_HELP_OR_HURT", "REBOOT_FOR_HAGS", "NO_GAME_FILES_TOUCHED" }, L"FiveM\\FiveM.exe", false, nullptr },
        { "valorant", "Valorant",
          { { "game_mode", false }, { "gamedvr_user", false }, { "power_high", false }, { "windowed_opt", true } },
          { "VANGUARD_UNTOUCHED", "NO_GAME_FILES_TOUCHED" }, nullptr, true, L"Riot Games\\Metadata\\valorant.live" },
    };
    return p;
}
const Profile* Find(const std::string& id) { for (const auto& p : Profiles()) if (id == p.id) return &p; return nullptr; }

std::wstring Known(REFKNOWNFOLDERID id) {
    wchar_t* p = nullptr; std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) r = p;
    if (p) CoTaskMemFree(p); return r;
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
    Json out = Json::object(), results = Json::array(); bool reboot = false, stopped = false; int ok = 0, failed = 0;
    for (const auto& m : p->members) {
        if (m.optional && !includeOptional) continue;
        Json r = Json::object(); r.set("tweak", m.tweak);
        if (stopped) { r.set("result", "skipped_after_rollback_failure"); results.push(r); continue; }
        std::string e; Json d = Tweaks_Apply(m.tweak, e);
        if (e.empty()) { r.set("result", "applied"); ++ok; if (d.getBool("reboot")) reboot = true; }
        else if (e == "ALREADY_APPLIED") r.set("result", "already_applied");
        else { r.set("result", e); ++failed; if (e == "ROLLBACK_FAILED" || e == "ROLLBACK_PENDING") stopped = true; }   // never stack changes on an unresolved rollback
        results.push(r);
    }
    out.set("id", id); out.set("results", results); out.set("ok", ok); out.set("failed", failed); out.set("reboot", reboot);
    Log("profile_applied", id); return out;
}

Json Profile_Revert(const std::string& id, std::string& err) {
    const Profile* p = Find(id); if (!p) { err = "UNKNOWN_PROFILE"; return Json(); }
    Json out = Json::object(), results = Json::array(); int ok = 0, failed = 0; bool reboot = false;
    for (const auto& m : p->members) {
        Json r = Json::object(); r.set("tweak", m.tweak); std::string e; Json d = Tweaks_Revert(m.tweak, e);
        if (e.empty()) { r.set("result", "reverted"); ++ok; if (d.getBool("reboot")) reboot = true; }
        else if (e == "NOTHING_TO_REVERT") r.set("result", "nothing_to_revert");
        else { r.set("result", e); ++failed; }
        results.push(r);
    }
    out.set("id", id); out.set("results", results); out.set("ok", ok); out.set("failed", failed); out.set("reboot", reboot);
    Log("profile_reverted", id); return out;
}

} // namespace bc
