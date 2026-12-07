// Tests for: benchexport.hpp (CSV/JSON export + Before/After report), profilebackup.hpp (per-profile backup/restore), recommend.hpp
#include "../src/json.hpp"
#include "../src/txstore.hpp"
#include "../src/benchexport.hpp"
#include "../src/profilebackup.hpp"
#include "../src/recommend.hpp"
#include <iostream>
#include <set>
#include <clocale>
using namespace bc;
static int pass = 0, fail = 0;
#define CHECK(c) do { if (c) ++pass; else { ++fail; std::cout << "  FAIL " << __FILE__ << ":" << __LINE__ << "  " #c "\n"; } } while (0)
#define SECTION(n) std::cout << "[" n "]\n"

static size_t columns(const std::string& line) {   // RFC 4180-aware column count of one record
    size_t n = 1; bool q = false; for (char c : line) { if (c == '"') q = !q; else if (c == ',' && !q) ++n; } return n;
}
static std::vector<std::string> records(const std::string& csv) {
    std::vector<std::string> r; size_t p = 0; while (p < csv.size()) { size_t e = csv.find("\r\n", p); if (e == std::string::npos) { r.push_back(csv.substr(p)); break; } r.push_back(csv.substr(p, e - p)); p = e + 2; } return r;
}
static Json statsOf(const std::vector<double>& v) { FrameStats s; std::string err; ComputeFrameStats(v, s, err); return StatsToJson(s); }
static Json run(const std::string& id, const std::string& label, const std::string& file, long long t, const std::vector<double>& frames, std::vector<std::string> tweaks = {}) {
    Json r = Json::object(); r.set("tx", id); r.set("status", "finished"); r.set("time", t); r.set("file", file); r.set("label", label); r.set("stats", statsOf(frames));
    Json tw = Json::array(); for (auto& x : tweaks) tw.push(Json(x)); r.set("tweaks", tw); return r;
}

static void test_csv() {
    SECTION("CSV primitives");
    CHECK(CsvCell("abc") == "abc"); CHECK(CsvCell("") == ""); CHECK(CsvCell("a,b") == "\"a,b\""); CHECK(CsvCell("say \"hi\"") == "\"say \"\"hi\"\"\"");
    CHECK(CsvCell("a\nb") == "\"a\nb\"");
    CHECK(CsvCell("=1+1") == "'=1+1"); CHECK(CsvCell("+1") == "'+1"); CHECK(CsvCell("-5") == "'-5"); CHECK(CsvCell("@SUM(A1)") == "'@SUM(A1)"); CHECK(CsvCell("\t=x") == "'\t=x" || CsvCell("\t=x") == "\"'\t=x\"");
    CHECK(CsvCell("=a,b") == "\"'=a,b\"");                 // injection + needs quoting
    CHECK(CsvNum(3.14159) == "3.142"); CHECK(CsvNum(-2.5, 2) == "-2.50"); CHECK(CsvNum(1000, 0) == "1000"); CHECK(CsvNum(0.0) == "0.000");
    CHECK(CsvNum(NAN) == ""); CHECK(CsvNum(INFINITY) == ""); CHECK(CsvNum(-INFINITY) == "");
    // locale independence (only meaningful if such a locale is installed; harmless otherwise)
    if (std::setlocale(LC_ALL, "de_DE.UTF-8") || std::setlocale(LC_ALL, "de_DE")) { CHECK(CsvNum(1.5) == "1.500"); std::setlocale(LC_ALL, "C"); }
    SECTION("unix time -> ISO");
    CHECK(UnixToIso(0) == "1970-01-01T00:00:00Z"); CHECK(UnixToIso(1700000000) == "2023-11-14T22:13:20Z"); CHECK(UnixToIso(951782400) == "2000-02-29T00:00:00Z");
    CHECK(UnixToIso(1709164800) == "2024-02-29T00:00:00Z"); CHECK(UnixToIso(-1) == "1969-12-31T23:59:59Z"); CHECK(UnixToIso(4102444799LL) == "2099-12-31T23:59:59Z");
}

static void test_runs_csv() {
    SECTION("runs -> CSV");
    Json runs = Json::array();
    runs.push(run("run1-1", "baseline", "a.csv", 1700000000, std::vector<double>(1000, 10.0)));
    runs.push(run("run2-2", "=HYPERLINK(1)", "b,c.csv", 1700000100, std::vector<double>(500, 8.0), { "game_mode", "hags" }));
    std::string csv = RunsToCsv(runs); auto rec = records(csv);
    CHECK(rec.size() == 3 && !rec.back().empty() && csv.size() >= 2 && csv.substr(csv.size() - 2) == "\r\n");   // header + 2 rows, every record ends with CRLF
    CHECK(columns(rec[0]) == 16); CHECK(columns(rec[1]) == 16); CHECK(columns(rec[2]) == 16);
    CHECK(rec[1].find("run1-1,2023-11-14T22:13:20Z,baseline,a.csv,1000,10.000,100.000") == 0);
    CHECK(rec[2].find("'=HYPERLINK(1)") != std::string::npos); CHECK(rec[2].find("\"b,c.csv\"") != std::string::npos);
    CHECK(rec[2].find("game_mode;hags") != std::string::npos);
    // 500 frames: 0.1% low invalid -> blank cell, not 0 and not a made-up number
    { size_t p = rec[2].find(",stutters"); (void)p; auto c = rec[2]; int idx = 0; size_t pos = 0; std::string cell13; bool q = false; std::string cur;
      for (char ch : c) { if (ch == '"') q = !q; if (ch == ',' && !q) { if (idx == 13) cell13 = cur; cur.clear(); ++idx; } else cur += ch; } CHECK(idx >= 13); CHECK(cell13.empty()); (void)pos; }
    CHECK(records(RunsToCsv(Json::array())).size() == 1);   // header only
    Json bad = Json::array(); Json x = Json::object(); x.set("tx", "nostats"); bad.push(x); CHECK(records(RunsToCsv(bad)).size() == 1);   // run without stats is skipped
    CHECK(csv.find("\r\n") != std::string::npos); CHECK(csv.find("\n") == csv.find("\r\n") + 1);
}

static void test_report() {
    SECTION("Before/After report");
    std::vector<double> base(1000, 10.0), fast(1000, 8.0);
    Json a = run("A", "before", "x.csv", 100, base), b = run("B", "after", "y.csv", 200, fast, { "hags" }), rep; std::string err;
    CHECK(BuildBeforeAfterReport(a, b, rep, err)); CHECK(rep.getString("overall") == "improved"); CHECK(!rep.getBool("sameConditions"));
    CHECK(rep.find("tweaksAddedInB")->size() == 1 && rep.find("tweaksAddedInB")->at(0).asString() == "hags"); CHECK(rep.find("tweaksRemovedInB")->size() == 0);
    CHECK(rep.find("metrics")->size() == 4); CHECK(rep.find("a")->getString("id") == "A"); CHECK(rep.find("b")->getString("label") == "after");
    auto has = [&](const Json& r, const char* c) { const Json* cv = r.find("caveats"); for (size_t i = 0; cv && i < cv->size(); ++i) if (cv->at(i).asString() == c) return true; return false; };
    CHECK(has(rep, "SINGLE_RUN_EACH_REPEAT_3_TIMES")); CHECK(!has(rep, "SHORT_CAPTURE")); CHECK(!has(rep, "SAME_TWEAKS_ANY_DIFFERENCE_IS_NOISE_OR_OTHER_FACTORS"));
    // regression
    Json rr; CHECK(BuildBeforeAfterReport(b, a, rr, err)); CHECK(rr.getString("overall") == "regressed");
    // within noise (+1%)
    Json c = run("C", "c", "z.csv", 300, std::vector<double>(1000, 9.9)); Json rn; CHECK(BuildBeforeAfterReport(a, c, rn, err)); CHECK(rn.getString("overall") == "no_significant_change");
    CHECK(rn.getBool("sameConditions")); CHECK(has(rn, "SAME_TWEAKS_ANY_DIFFERENCE_IS_NOISE_OR_OTHER_FACTORS"));
    // mixed: better average, much worse tail
    std::vector<double> spiky(980, 8.0); for (int i = 0; i < 20; ++i) spiky.push_back(40.0);
    Json d = run("D", "spiky", "w.csv", 400, spiky), rm; CHECK(BuildBeforeAfterReport(a, d, rm, err)); CHECK(rm.getString("overall") == "mixed");
    // caveats: short capture, 0.1% low unavailable, same file, very different length
    Json s1 = run("S1", "s1", "same.csv", 1, std::vector<double>(200, 10.0)), s2 = run("S2", "s2", "same.csv", 2, std::vector<double>(1000, 10.0)), rs;
    CHECK(BuildBeforeAfterReport(s1, s2, rs, err)); CHECK(has(rs, "SHORT_CAPTURE")); CHECK(has(rs, "LOW01_UNAVAILABLE_UNDER_1000_FRAMES")); CHECK(has(rs, "SAME_CAPTURE_FILE_USED_FOR_BOTH")); CHECK(has(rs, "CAPTURE_LENGTH_DIFFERS_OVER_50_PERCENT"));
    CHECK(rs.find("metrics")->size() == 3);                // low01 row omitted when either run lacks it
    // errors
    Json out; CHECK(!BuildBeforeAfterReport(a, a, out, err) && err == "SAME_RUN");
    Json broken = Json::object(); broken.set("tx", "X"); CHECK(!BuildBeforeAfterReport(a, broken, out, err) && err == "RUN_CORRUPT");
    Json zero = a; zero.set("stats", Json::object()); zero.set("tx", "Z"); CHECK(!BuildBeforeAfterReport(a, zero, out, err) && err == "RUN_CORRUPT");
    // report CSV
    auto rec = records(ReportToCsv(rep)); CHECK(rec.size() == 5); CHECK(rec[0] == "metric,a,b,delta_pct,verdict,run_a,run_b,overall"); CHECK(columns(rec[1]) == 8);
    CHECK(rec[1].find("avgFps,100.000,125.000,25.00,better,A,B,improved") == 0); CHECK(rec[4].find("p99FrameMs,10.000,8.000,-20.00,better") == 0);   // negative number must NOT be apostrophe-prefixed
    CHECK(rep.dump().find("improved") != std::string::npos);   // JSON export is the report itself
}

static void test_export_names() {
    SECTION("export file names");
    CHECK(ValidBenchExportName("bench-export-1700000000-1.csv")); CHECK(ValidBenchExportName("bench-export-1700000000-12.json")); CHECK(ValidBenchExportName("bench-export-1.csv"));
    CHECK(!ValidBenchExportName("bench-export-.csv")); CHECK(!ValidBenchExportName("bench-export-17--2.csv")); CHECK(!ValidBenchExportName("bench-export--17.csv")); CHECK(!ValidBenchExportName("bench-export-17-.csv"));
    CHECK(!ValidBenchExportName("bench-export-17.exe")); CHECK(!ValidBenchExportName("bench-export-17.csv.exe")); CHECK(!ValidBenchExportName("bench-export-abc.csv")); CHECK(!ValidBenchExportName("bench-export-../17.csv"));
    CHECK(!ValidBenchExportName("bench-export-17\\18.csv")); CHECK(!ValidBenchExportName("evil-export-17.csv")); CHECK(!ValidBenchExportName("")); CHECK(!ValidBenchExportName(std::string(70, '1') + ".csv"));
    CHECK(!ValidBenchExportName("history-export-1700000000.json"));     // other export families must not validate here
}

static ProfileBackupDoc sampleDoc() {
    ProfileBackupDoc d; d.profile = "fivem"; d.created = 1700000000; d.tracked = true;
    d.states = { {"game_mode", true}, {"gamedvr_user", true}, {"power_high", false}, {"windowed_opt", false}, {"hags", true} }; d.held = { "game_mode", "gamedvr_user" }; return d;
}
static void test_profile_backup() {
    SECTION("profile backup file validation");
    ProfileBackupDoc out; std::string err; const std::string good = BuildProfileBackup(sampleDoc());
    CHECK(ValidateProfileBackup(good, out, err)); CHECK(out.profile == "fivem" && out.tracked && out.states.size() == 5 && out.held.size() == 2 && out.created == 1700000000);
    CHECK(out.states[0].first == "game_mode" && out.states[0].second && !out.states[2].second);
    { std::string t = good; size_t p = t.find("\"applied\":true"); t.replace(p, 14, "\"applied\":false"); CHECK(!ValidateProfileBackup(t, out, err) && err == "BACKUP_CHECKSUM_MISMATCH"); }
    { std::string t = good; size_t p = t.find("\"fivem\""); t.replace(p, 7, "\"valorant\""); CHECK(!ValidateProfileBackup(t, out, err) && err == "BACKUP_CHECKSUM_MISMATCH"); }   // cannot re-target a backup to another profile
    CHECK(!ValidateProfileBackup("nope", out, err) && err == "BACKUP_NOT_JSON"); CHECK(!ValidateProfileBackup("[]", out, err) && err == "BACKUP_NOT_JSON");
    { std::string t = good; size_t p = t.find("black_core_profile_backup"); t.replace(p, 25, "black_core_backup_xxxxxxx"); CHECK(!ValidateProfileBackup(t, out, err) && err == "BACKUP_WRONG_FORMAT"); }
    { std::string t = good; size_t p = t.find("\"version\":1"); t.replace(p, 11, "\"version\":2"); CHECK(!ValidateProfileBackup(t, out, err) && err == "BACKUP_UNSUPPORTED_VERSION"); }
    CHECK(!ValidateProfileBackup("{\"format\":\"black_core_profile_backup\",\"version\":1,\"profile\":\"x\"}", out, err) && err == "BACKUP_INCOMPLETE");
    { ProfileBackupDoc d = sampleDoc(); d.profile = "bad id"; CHECK(!ValidateProfileBackup(BuildProfileBackup(d), out, err) && err == "BACKUP_INCOMPLETE"); }
    { ProfileBackupDoc d = sampleDoc(); d.states.push_back({"game_mode", false}); CHECK(!ValidateProfileBackup(BuildProfileBackup(d), out, err) && err == "BACKUP_BAD_STATE"); }       // duplicate
    { ProfileBackupDoc d = sampleDoc(); d.states.push_back({"", true}); CHECK(!ValidateProfileBackup(BuildProfileBackup(d), out, err) && err == "BACKUP_BAD_STATE"); }
    { ProfileBackupDoc d = sampleDoc(); d.states.push_back({"..\\x", true}); CHECK(!ValidateProfileBackup(BuildProfileBackup(d), out, err) && err == "BACKUP_BAD_STATE"); }
    { ProfileBackupDoc d = sampleDoc(); d.held.push_back("a/b"); CHECK(!ValidateProfileBackup(BuildProfileBackup(d), out, err) && err == "BACKUP_BAD_STATE"); }
    { ProfileBackupDoc d; d.profile = "p"; for (int i = 0; i < 65; ++i) d.states.push_back({"t" + std::to_string(i), true}); CHECK(!ValidateProfileBackup(BuildProfileBackup(d), out, err) && err == "BACKUP_BAD_STATE"); }
    { // "applied" must be a real boolean, not a string (checksum recomputed so only the type is wrong)
      Json st = Json::array(); Json e = Json::object(); e.set("id", "game_mode"); e.set("applied", "true"); st.push(e); Json h = Json::array();
      Json o = Json::object(); o.set("format", "black_core_profile_backup"); o.set("version", 1); o.set("profile", "fivem"); o.set("created", 1); o.set("tracked", false); o.set("states", st); o.set("held", h);
      o.set("checksum", ProfileBackupChecksum("fivem", st, h)); CHECK(!ValidateProfileBackup(o.dump(), out, err) && err == "BACKUP_BAD_STATE"); }
    CHECK(!ValidateProfileBackup(std::string(2u << 20, ' '), out, err));   // over the 1 MB parse cap
    SECTION("profile backup names");
    std::string p;
    CHECK(ParseProfileBackupName("profile-backup-fivem-1700000000123.json", p) && p == "fivem"); CHECK(ParseProfileBackupName("profile-backup-my-game-5.json", p) && p == "my-game");
    CHECK(ValidProfileBackupName("profile-backup-valorant-1.json")); CHECK(!ValidProfileBackupName("profile-backup-fivem.json")); CHECK(!ValidProfileBackupName("profile-backup-fivem-12x.json"));
    CHECK(!ValidProfileBackupName("profile-backup--123.json")); CHECK(!ValidProfileBackupName("profile-backup-../x-1.json")); CHECK(!ValidProfileBackupName("profile-backup-a/b-1.json"));
    CHECK(!ValidProfileBackupName("profile-backup-fivem-1.json.exe")); CHECK(!ValidProfileBackupName("profile-backup-fivem-1.txt")); CHECK(!ValidProfileBackupName("history-export-1700000000.json")); CHECK(!ValidProfileBackupName("profile-backup-fivem-.json"));
    CHECK(!ValidProfileBackupName("profile-backup-" + std::string(70, 'a') + "-1.json"));
}

static void test_profile_restore() {
    SECTION("profile restore plan + ownership");
    const std::vector<std::string> members = { "game_mode", "gamedvr_user", "power_high", "windowed_opt", "hags" };
    ProfileBackupDoc d = sampleDoc(); d.states.push_back({"svc_diagtrack", true});       // NOT a member: must never be touched
    d.states.push_back({"ghost_tweak", true});                                           // also not a member
    std::vector<CurrentState> cur = { {"game_mode", true, true}, {"gamedvr_user", false, true}, {"power_high", true, true}, {"windowed_opt", true, false}, {"hags", false, false}, {"svc_diagtrack", false, true} };
    ProfileState st; st.Track("fivem");
    auto plan = PlanProfileRestore(d, members, cur, st); auto act = [&](const std::string& id) { for (auto& x : plan) if (x.id == id) return x.action; return std::string("MISSING"); };
    CHECK(plan.size() == 7);
    CHECK(act("game_mode") == "none");                       // backup on, now on
    CHECK(act("gamedvr_user") == "apply");                   // backup on, now off
    CHECK(act("power_high") == "revert");                    // backup off, now on, we have a transaction to revert
    CHECK(act("windowed_opt") == "skip_unrevertable");       // backup off, now on, but no transaction (applied outside the engine)
    CHECK(act("hags") == "apply");
    CHECK(act("svc_diagtrack") == "skip_not_member"); CHECK(act("ghost_tweak") == "skip_not_member");
    // member missing from the live catalog
    { std::vector<CurrentState> c2 = { {"game_mode", true, true} }; auto p2 = PlanProfileRestore(d, members, c2, st); int unk = 0; for (auto& x : p2) if (x.action == "skip_unknown") ++unk; CHECK(unk == 4); }
    // a tweak another profile still holds is NOT reverted by this restore
    st.Claim("valorant", "power_high"); plan = PlanProfileRestore(d, members, cur, st); CHECK(act("power_high") == "keep_shared");
    // ownership restore
    ProfileState o; o.Track("valorant"); o.Claim("valorant", "game_mode"); o.Claim("fivem", "hags");
    ProfileBackupDoc dd = sampleDoc(); dd.held = { "game_mode", "svc_diagtrack", "game_mode", "gamedvr_user" };   // non-member + duplicate in a (hand-edited) file
    RestoreOwnership(o, dd, members); CHECK(o.held["fivem"].size() == 2); CHECK(o.Holds("fivem", "game_mode") && o.Holds("fivem", "gamedvr_user")); CHECK(!o.Holds("fivem", "svc_diagtrack")); CHECK(!o.Holds("fivem", "hags"));
    CHECK(o.Holds("valorant", "game_mode"));                 // other profiles untouched
    dd.tracked = false; RestoreOwnership(o, dd, members); CHECK(!o.Tracked("fivem")); CHECK(o.Tracked("valorant"));
    ProfileState rt; CHECK(ProfileState::FromJson(o.ToJson(), rt));   // result must still pass the strict state-file validation
}

static void test_recommend() {
    SECTION("recommended column");
    std::set<std::string> bases; for (const auto& m : CatalogMeta()) {
        Json r = RecommendationJson(m, 1, false); CHECK(r.getString("basis") == (m.documented ? "microsoft_docs" : "community_unverified"));
        CHECK(!r.getBool("measured", true)); CHECK(r.getString("verify") == "benchmark_before_after"); bases.insert(r.getString("basis")); }
    CHECK(bases.size() == 2);                                // both kinds exist in the catalog
    CHECK(RecommendationJson(*FindMeta("hags"), 1, true).getBool("reboot")); CHECK(RecommendationJson(*FindMeta("game_mode"), 0, false).getString("basis") == "community_unverified");
}

int main() {
    test_csv(); test_runs_csv(); test_report(); test_export_names(); test_profile_backup(); test_profile_restore(); test_recommend();
    std::cout << "\nRESULT: " << pass << " passed, " << fail << " failed\n"; return fail ? 1 : 0;
}
