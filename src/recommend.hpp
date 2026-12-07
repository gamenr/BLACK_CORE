// "Recommended" column for the catalog / policy views (portable, unit-tested).
// Honest by construction: the recommended VALUE is the catalog target; the app states where that recommendation comes from
// and that no benefit has been measured on this PC until the user runs a Before/After benchmark.
#pragma once
#include "json.hpp"
#include "catalogmeta.hpp"

namespace bc {
// basis: microsoft_docs (value described by Microsoft documentation) | community_unverified (not documented; behaviour observed)
// measured is always false here: only the benchmark A/B report can show an effect, and it is per PC.
inline Json RecommendationJson(const TweakMeta& m, int risk, bool reboot) {
    Json o = Json::object();
    o.set("basis", m.documented ? "microsoft_docs" : "community_unverified");
    o.set("measured", false); o.set("verify", "benchmark_before_after");
    o.set("risk", risk); o.set("reboot", reboot);
    o.set("valuesSee", "registry[].target");      // the recommended values are the catalog targets (shown next to Default / Current)
    return o;
}
} // namespace bc
