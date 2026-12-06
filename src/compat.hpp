// Portable Windows-build compatibility rules (pure functions).
#pragma once
#include "json.hpp"
#include "catalogmeta.hpp"
#include <string>

namespace bc {

struct BuildInfo { unsigned build = 0; std::string edition; };   // edition = EditionID, e.g. "Core", "Professional"

inline const char* WindowsFamily(unsigned build) { return build >= 22000 ? "Windows 11" : (build >= 10240 ? "Windows 10" : "Unsupported"); }

// Editions without the Local Group Policy Editor (gpedit.msc).
inline bool EditionHasGpedit(const std::string& e) {
    return !(e == "Core" || e == "CoreN" || e == "CoreSingleLanguage" || e == "CoreCountrySpecific");
}

// Is a catalog entry usable on this build? reason is a stable code the UI can translate.
inline bool TweakSupported(const TweakMeta& m, const BuildInfo& b, std::string& reason) {
    if (b.build == 0) { reason = "build_unknown"; return false; }
    if (b.build < m.minBuild) { reason = "build_too_old"; return false; }
    reason.clear(); return true;
}

// Full compatibility report: per-tweak support + policy-editor availability.
inline Json CompatReport(const BuildInfo& b) {
    Json o = Json::object();
    o.set("family", WindowsFamily(b.build)); o.set("build", static_cast<unsigned>(b.build));
    o.set("edition", b.edition); o.set("gpedit", EditionHasGpedit(b.edition));
    Json arr = Json::array();
    for (const auto& m : CatalogMeta()) {
        std::string why; const bool ok = TweakSupported(m, b, why);
        Json t = Json::object();
        t.set("id", m.id); t.set("supported", ok); t.set("reason", why); t.set("minBuild", static_cast<unsigned>(m.minBuild));
        if (m.admxFile[0] && !EditionHasGpedit(b.edition)) t.set("policyNote", "NO_GPEDIT_ON_THIS_EDITION");
        arr.push(t);
    }
    o.set("tweaks", arr);
    return o;
}

} // namespace bc
