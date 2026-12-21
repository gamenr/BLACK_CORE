// Build: g++ -std=c++20 -I ../src -include set -o audit audit_test.cpp && ./audit   (portable logic only; no Windows needed)
#include "benchmark.hpp"
#include "dnsproto.hpp"
#include "backuplogic.hpp"
#include "compat.hpp"
#include "diaglogic.hpp"
#include "catalogmeta.hpp"
#include "profilestate.hpp"
#include <cstdio>
#include <set>
using namespace bc;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)
static bool approx_equal(double a, double b, double t = 0.01) { return std::fabs(a - b) <= t; }

int main() {
    // ---- benchmark: 2000 frames @10ms + 20 frames @50ms
    std::vector<double> ms(2000, 10.0); for (int i = 0; i < 20; ++i) ms.push_back(50.0);
    FrameStats s; std::string err;
    CHECK(ComputeFrameStats(ms, s, err));
    CHECK(s.frames == 2020); CHECK(approx_equal(s.medianFrameMs, 10.0));
    CHECK(approx_equal(s.avgFrameMs, (2000 * 10.0 + 20 * 50.0) / 2020.0, 1e-6));
    CHECK(approx_equal(s.low1Fps, 1000.0 / ((20 * 50.0 + 1 * 10.0) / 21.0), 1e-3));   // worst 21 frames (1% of 2020, rounded up)
    CHECK(s.low01Valid); CHECK(s.stutters == 20); CHECK(approx_equal(s.minFps, 20.0)); CHECK(approx_equal(s.maxFps, 100.0));
    std::vector<double> few(99, 10.0); CHECK(!ComputeFrameStats(few, s, err) && err == "TOO_FEW_FRAMES");
    std::vector<double> sm(500, 8.0); FrameStats s2; CHECK(ComputeFrameStats(sm, s2, err)); CHECK(!s2.low01Valid);     // <1000 frames: no 0.1% low
    // garbage frames are dropped
    std::vector<double> g(300, 10.0); g.push_back(-5); g.push_back(0); g.push_back(99999); g.push_back(NAN); FrameStats s3; CHECK(ComputeFrameStats(g, s3, err)); CHECK(s3.frames == 300);

    // ---- parsing
    std::vector<double> out;
    CHECK(ParseFrameTimes("Application,ProcessID,MsBetweenPresents,Dropped\nA.exe,1,16.7,0\nA.exe,1,16.6,0\n", out, err) && out.size() == 2 && approx_equal(out[0], 16.7));
    CHECK(ParseFrameTimes("\xEF\xBB\xBF" "FrameTime;x\n8.3;a\n8.4;b\n", out, err) && out.size() == 2);      // BOM + ';' separator
    CHECK(ParseFrameTimes("10\n11\n12\n", out, err) && out.size() == 3);
    CHECK(!ParseFrameTimes("a,b,c\n1,2,3\n", out, err) && err == "NO_FRAMETIME_COLUMN");
    CHECK(!ParseFrameTimes("", out, err));

    // ---- A/B: tiny change must be reported as noise, big change as better/worse
    std::vector<double> fast(1500, 8.0), slow(1500, 10.0), slow2(1500, 10.2);
    FrameStats a, b, c; ComputeFrameStats(slow, a, err); ComputeFrameStats(slow2, b, err); ComputeFrameStats(fast, c, err);
    Json n = CompareStats(a, b); CHECK(n.dump().find("within_noise") != std::string::npos);
    Json big = CompareStats(a, c); CHECK(big.dump().find("\"better\"") != std::string::npos);

    // ---- DNS
    auto q = BuildDnsQuery(0x1234, "example.com"); CHECK(q.size() == 12 + 13 + 4); CHECK(q[0] == 0x12 && q[1] == 0x34);
    CHECK(BuildDnsQuery(1, "bad host").empty()); CHECK(BuildDnsQuery(1, "a..b").empty()); CHECK(!ValidHostname(std::string(64, 'a') + ".com"));
    // A header-only packet is not a valid response: parser requires the echoed question.
    auto rep = BuildDnsQuery(0x1234, "example.com");
    CHECK(!rep.empty());
    rep[2] = 0x81; rep[3] = 0x80; // QR=1, standard response, NOERROR
    rep[6] = 0; rep[7] = 0;      // zero answers: structurally valid, not a successful lookup
    DnsReply r = ParseDnsReply(rep.data(), rep.size(), 0x1234, "example.com");
    CHECK(r.valid && !DnsSuccess(r));
    CHECK(!ParseDnsReply(rep.data(), rep.size(), 0x9999, "example.com").valid); // wrong id
    auto badFlags = rep; badFlags[2] = 0x01;
    CHECK(!ParseDnsReply(badFlags.data(), badFlags.size(), 0x1234, "example.com").valid); // not a response
    CHECK(!ParseDnsReply(rep.data(), 5, 0x1234, "example.com").valid);
    Json sum = SummarizeLatencies({ 10, 30, 20 }, 4); CHECK(approx_equal(sum.getNumber("lossPct"), 25.0)); CHECK(approx_equal(sum.getNumber("medianMs"), 20.0));
    CHECK(approx_equal(SummarizeLatencies({}, 5).getNumber("lossPct"), 100.0));

    // ---- backup validation (same document shape Tweaks_ExportBackup writes)
    Json txs = Json::array(); { Json t = Json::object(); t.set("id", "tx1"); t.set("tweak", "hags"); t.set("status", "applied"); txs.push(t); }
    Json st = Json::array(); { Json e = Json::object(); e.set("id", "hags"); e.set("applied", true); st.push(e); }
    Json doc = Json::object(); doc.set("format", "black_core_backup"); doc.set("version", 1); doc.set("created", 1700000000LL);
    doc.set("checksum", TxStore::checksum(txs.dump())); doc.set("states", st); doc.set("txs", txs);
    BackupDoc bd; CHECK(ValidateBackup(doc.dump(), bd, err)); CHECK(bd.states.size() == 1 && bd.states[0].first == "hags" && bd.states[0].second);
    std::string tampered = doc.dump(); size_t p = tampered.find("\"status\":\"applied\""); CHECK(p != std::string::npos); tampered.replace(p, 18, "\"status\":\"pending\"");   // edit a tx -> checksum must break
    CHECK(!ValidateBackup(tampered, bd, err) && err == "BACKUP_CHECKSUM_MISMATCH");
    CHECK(!ValidateBackup("not json", bd, err) && err == "BACKUP_NOT_JSON");
    Json wf = doc; wf.set("format", "other"); CHECK(!ValidateBackup(wf.dump(), bd, err) && err == "BACKUP_WRONG_FORMAT");
    Json wv = doc; wv.set("version", 2); CHECK(!ValidateBackup(wv.dump(), bd, err) && err == "BACKUP_UNSUPPORTED_VERSION");
    Json badid = Json::object(); { Json e = Json::object(); e.set("id", std::string(80, 'x')); e.set("applied", true); Json s2a = Json::array(); s2a.push(e);
        badid = doc; badid.set("states", s2a); } CHECK(!ValidateBackup(badid.dump(), bd, err) && err == "BACKUP_BAD_STATE");

    // ---- compatibility
    CHECK(std::string(WindowsFamily(26200)) == "Windows 11"); CHECK(std::string(WindowsFamily(19045)) == "Windows 10"); CHECK(std::string(WindowsFamily(9600)) == "Unsupported");
    CHECK(!EditionHasGpedit("Core")); CHECK(EditionHasGpedit("Professional"));
    BuildInfo old{ 10240, "Professional" }, none{ 0, "" }; std::string why;
    for (const auto& m : CatalogMeta()) if (std::string(m.id) == "hags") { CHECK(!TweakSupported(m, old, why) && why == "build_too_old"); CHECK(!TweakSupported(m, none, why) && why == "build_unknown"); BuildInfo ok{ 19041, "Core" }; CHECK(TweakSupported(m, ok, why)); }
    Json rep2 = CompatReport(BuildInfo{ 22631, "Core" }); CHECK(rep2.dump().find("NO_GPEDIT_ON_THIS_EDITION") != std::string::npos);

    // ---- diagnostics decoders
    CHECK(DecodePrioritySeparation(-1).getString("source") == "windows_default");
    Json ps = DecodePrioritySeparation(0x26); CHECK(ps.getString("interval") == "short" && ps.getString("length") == "variable" && ps.getString("foregroundBoost") == "3:1");
    CHECK(std::string(BoostModeName(2)) == "aggressive"); CHECK(std::string(BoostModeName(99)) == "unknown");
    CHECK(ServiceVerdict(true, "running", 2).getString("verdict") == "blocked_active_dependents");
    CHECK(ServiceVerdict(false, "", 0).getString("verdict") == "not_installed");
    CHECK(CpuFindings(0, -1, -1, -1, -1, -1, 0, 8).dump().find("BOOST_DISABLED_ON_AC") != std::string::npos);
    CHECK(CpuFindings(1, 5, 100, 20, 10, 2, 0, 8).size() == 0);   // all-default values -> no findings
    CHECK(TcpFindings(-1, -1, -1, -1).size() == 0);

    // ---- catalog meta sanity: unique ids, every non-empty source is https, documented entries carry a source
    std::set<std::string> ids;
    for (const auto& m : CatalogMeta()) { CHECK(ids.insert(m.id).second); if (m.source[0]) CHECK(std::string(m.source).rfind("https://", 0) == 0); if (m.documented && !m.source[0]) std::printf("note: '%s' is marked documented but has no source URL\n", m.id); }

    // ---- profile ownership (revert must only undo what the profile itself switched on)
    {
        ProfileState ps;
        // FiveM applies game_mode itself, then Valorant finds it ALREADY_APPLIED while another profile holds it
        ps.Track("fivem"); ps.Claim("fivem", "game_mode"); ps.Claim("fivem", "power_high");
        ps.Track("valorant");
        CHECK(ClassifyAlreadyApplied(ps, "valorant", "game_mode") == AlreadyOwner::SharedWithOther); ps.Claim("valorant", "game_mode");
        CHECK(ClassifyAlreadyApplied(ps, "valorant", "game_mode") == AlreadyOwner::ThisProfile);
        // a tweak the user switched on by hand is never ours
        CHECK(ClassifyAlreadyApplied(ps, "valorant", "windowed_opt") == AlreadyOwner::User);
        CHECK(PlanRevert(ps, "valorant", "windowed_opt", true) == RevertAction::KeepUserApplied);
        CHECK(PlanRevert(ps, "valorant", "windowed_opt", false) == RevertAction::NothingToRevert);
        // reverting Valorant must NOT switch off game_mode while FiveM still holds it
        CHECK(PlanRevert(ps, "valorant", "game_mode", true) == RevertAction::KeepShared); ps.Release("valorant", "game_mode");
        CHECK(!ps.Holds("valorant", "game_mode")); CHECK(ps.Holds("fivem", "game_mode"));
        // last holder does revert it; a tweak only one profile holds reverts normally
        CHECK(PlanRevert(ps, "fivem", "game_mode", true) == RevertAction::Revert);
        CHECK(PlanRevert(ps, "fivem", "power_high", true) == RevertAction::Revert);
        // user already reverted it manually: release claim, nothing to do
        CHECK(PlanRevert(ps, "fivem", "power_high", false) == RevertAction::NothingToRevert);
        // order independence: revert FiveM first while Valorant holds game_mode too
        ProfileState q; q.Claim("fivem", "game_mode"); q.Claim("valorant", "game_mode");
        CHECK(PlanRevert(q, "fivem", "game_mode", true) == RevertAction::KeepShared); q.Release("fivem", "game_mode");
        CHECK(PlanRevert(q, "valorant", "game_mode", true) == RevertAction::Revert);
        // profile applied before tracking existed -> old behaviour (revert every member)
        CHECK(PlanRevert(ProfileState(), "fivem", "game_mode", true) == RevertAction::Legacy);
        // an empty-but-tracked profile is NOT legacy (it was applied, and held nothing)
        ProfileState e; e.Track("fivem"); CHECK(PlanRevert(e, "fivem", "game_mode", true) == RevertAction::KeepUserApplied);
        // persistence round trip + strict validation
        ProfileState back; Json j = ps.ToJson(); CHECK(ProfileState::FromJson(j, back)); CHECK(back.Holds("fivem", "game_mode") && back.Tracked("valorant"));
        ProfileState x; Json bad = Json::object(); bad.set("version", 2); bad.set("profiles", Json::object()); CHECK(!ProfileState::FromJson(bad, x));
        Json notArr = Json::object(), pr = Json::object(); pr.set("fivem", "oops"); notArr.set("version", 1); notArr.set("profiles", pr); CHECK(!ProfileState::FromJson(notArr, x));
        Json longId = Json::object(), pr2 = Json::object(), arr2 = Json::array(); arr2.push(Json(std::string(65, 'a'))); pr2.set("fivem", arr2); longId.set("version", 1); longId.set("profiles", pr2); CHECK(!ProfileState::FromJson(longId, x));
        CHECK(!ProfileState::FromJson(Json::array(), x));
    }
    // ---- catalog: every entry marked documented must carry a source (fixed: power_high, adid_off)
    for (const auto& m : CatalogMeta()) { if (m.documented) CHECK(m.source[0] != 0); if (std::string(m.id) == "adid_off") CHECK(!m.documented); }
    std::printf(fails ? "\n%d FAILED\n" : "\nall audit tests passed\n", fails);
    return fails ? 1 : 0;
}
