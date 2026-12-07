// Ownership bookkeeping for gaming profiles (portable, unit-tested).
// Problem it solves: reverting a profile must only undo what THAT profile switched on.
//  - a tweak the user had already applied by hand is never reverted by a profile
//  - a tweak shared by two profiles (e.g. game_mode in FiveM and Valorant) stays on until the last holder lets go
#pragma once
#include "json.hpp"
#include <map>
#include <vector>
#include <string>
#include <algorithm>

namespace bc {

struct ProfileState {
    std::map<std::string, std::vector<std::string>> held;   // profile id -> tweak ids it holds (key present = tracked)

    bool Tracked(const std::string& p) const { return held.count(p) != 0; }
    bool Holds(const std::string& p, const std::string& t) const {
        auto it = held.find(p); return it != held.end() && std::find(it->second.begin(), it->second.end(), t) != it->second.end();
    }
    bool HeldByOther(const std::string& p, const std::string& t) const {
        for (const auto& kv : held) if (kv.first != p && std::find(kv.second.begin(), kv.second.end(), t) != kv.second.end()) return true;
        return false;
    }
    void Track(const std::string& p) { held[p]; }                       // creates an empty entry
    void Claim(const std::string& p, const std::string& t) { auto& v = held[p]; if (std::find(v.begin(), v.end(), t) == v.end()) v.push_back(t); }
    void Release(const std::string& p, const std::string& t) { auto it = held.find(p); if (it != held.end()) it->second.erase(std::remove(it->second.begin(), it->second.end(), t), it->second.end()); }

    Json ToJson() const {
        Json o = Json::object(), pr = Json::object();
        for (const auto& kv : held) { Json a = Json::array(); for (const auto& t : kv.second) a.push(Json(t)); pr.set(kv.first, a); }
        o.set("version", 1); o.set("profiles", pr); return o;
    }
    // Strict: anything unexpected makes the whole file invalid (caller then sets it aside instead of trusting it).
    static bool FromJson(const Json& d, ProfileState& out) {
        if (!d.isObject() || static_cast<int>(d.getNumber("version")) != 1) return false;
        const Json* pr = d.find("profiles"); if (!pr || !pr->isObject() || pr->size() > 32) return false;
        ProfileState s;
        for (const auto& k : pr->keys()) {
            const Json* a = pr->find(k); if (k.empty() || k.size() > 64 || !a || !a->isArray() || a->size() > 64) return false;
            auto& v = s.held[k];
            for (size_t i = 0; i < a->size(); ++i) { const Json& e = a->at(i); if (!e.isString() || e.asString().empty() || e.asString().size() > 64) return false; v.push_back(e.asString()); }
        }
        out = s; return true;
    }
};

// What to do with a member after Tweaks_Apply answered ALREADY_APPLIED.
enum class AlreadyOwner { ThisProfile, SharedWithOther, User };
inline AlreadyOwner ClassifyAlreadyApplied(const ProfileState& s, const std::string& p, const std::string& t) {
    if (s.Holds(p, t)) return AlreadyOwner::ThisProfile;
    if (s.HeldByOther(p, t)) return AlreadyOwner::SharedWithOther;
    return AlreadyOwner::User;                                           // applied by hand: not ours, never reverted by a profile
}

enum class RevertAction { Legacy, Revert, KeepShared, KeepUserApplied, NothingToRevert };
// `tweakApplied` = the tweak is currently in effect. Legacy = profile applied before tracking existed (old behaviour: revert all).
inline RevertAction PlanRevert(const ProfileState& s, const std::string& p, const std::string& t, bool tweakApplied) {
    if (!s.Tracked(p)) return RevertAction::Legacy;
    if (!s.Holds(p, t)) return tweakApplied ? RevertAction::KeepUserApplied : RevertAction::NothingToRevert;
    if (!tweakApplied) return RevertAction::NothingToRevert;            // user already reverted it by hand: just release our claim
    return s.HeldByOther(p, t) ? RevertAction::KeepShared : RevertAction::Revert;
}

} // namespace bc
