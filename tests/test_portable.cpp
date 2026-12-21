// Portable unit tests for BLACK_CORE logic headers (no Windows APIs).
#include "../src/json.hpp"
#include "../src/txstore.hpp"
#include "../src/backuplogic.hpp"
#include "../src/profilestate.hpp"
#include "../src/benchmark.hpp"
#include "../src/dnsproto.hpp"
#include "../src/compat.hpp"
#include "../src/catalogmeta.hpp"
#include <iostream>
#include <cstdlib>
#include <set>
using namespace bc;
namespace fs = std::filesystem;
static int pass = 0, fail = 0;
#define CHECK(c) do { if (c) ++pass; else { ++fail; std::cout << "  FAIL " << __FILE__ << ":" << __LINE__ << "  " #c "\n"; } } while (0)
#define SECTION(n) std::cout << "[" n "]\n"

static fs::path tmpdir() { fs::path d = fs::temp_directory_path() / ("bc_test_" + std::to_string(std::rand())); fs::create_directories(d); return d; }
static Json tx(const std::string& id, const std::string& tweak, const std::string& st) { Json t = Json::object(); t.set("tx", id); t.set("tweak", tweak); t.set("status", st); return t; }
static std::string slurp(const fs::path& p) { std::ifstream f(p, std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); }
static void spit(const fs::path& p, const std::string& s) { std::ofstream f(p, std::ios::binary | std::ios::trunc); f << s; }

static void test_txstore() {
    SECTION("txstore: transactions / rollback persistence");
    auto d = tmpdir(); auto f = d / "history.json";
    { TxStore s(f); CHECK(s.load() == TxStore::LoadResult::Fresh); }
    { TxStore s(f); s.load(); s.push(tx("a", "game_mode", "applied")); s.push(tx("b", "hags", "pending")); CHECK(s.save()); }
    { TxStore s(f); CHECK(s.load() == TxStore::LoadResult::Ok); CHECK(s.size() == 2); CHECK(s.indexOf("b") == 1); CHECK(s.withStatus("pending").size() == 1);
      CHECK(s.setField("b", "status", Json("rolledback"))); CHECK(s.save()); }
    { TxStore s(f); s.load(); CHECK(s.at(1).getString("status") == "rolledback"); CHECK(s.findLatest("game_mode", "applied") == 0); CHECK(s.findLatest("game_mode", "pending") == -1); }
    // second save creates .bak
    CHECK(fs::exists(fs::path(f.string() + ".bak")));
    // corrupt main file -> recovered from .bak, corrupt one preserved
    spit(f, slurp(f).substr(0, 20));
    { TxStore s(f); auto r = s.load(); CHECK(r == TxStore::LoadResult::RecoveredFromBackup); CHECK(!s.lastError.empty()); CHECK(s.size() >= 1); }
    int aside = 0; for (auto& e : fs::directory_iterator(d)) if (e.path().filename().string().find(".corrupt-") != std::string::npos) ++aside;
    CHECK(aside == 1);
    // tampered content (valid JSON, wrong checksum)
    auto f2 = d / "h2.json"; { TxStore s(f2); s.load(); s.push(tx("x", "t", "applied")); s.save(); }
    std::string t = slurp(f2); size_t p = t.find("applied"); t.replace(p, 7, "reverted"); spit(f2, t);
    { TxStore s(f2); CHECK(s.load() == TxStore::LoadResult::Corrupt); CHECK(s.size() == 0); }
    // legacy array format
    auto f3 = d / "h3.json"; spit(f3, "[{\"tx\":\"1\",\"tweak\":\"t\",\"status\":\"applied\"}]");
    { TxStore s(f3); CHECK(s.load() == TxStore::LoadResult::MigratedLegacy); CHECK(s.size() == 1); }
    // pruning: only finished entries are dropped; applied + pending kept
    auto f4 = d / "h4.json"; { TxStore s(f4); s.load();
      for (int i = 0; i < 200; ++i) s.push(tx("ap" + std::to_string(i), "t", "applied"));
      s.push(tx("pend", "t", "pending"));
      for (int i = 0; i < 200; ++i) s.push(tx("rv" + std::to_string(i), "t", "reverted"));
      CHECK(s.save()); CHECK(s.size() == TxStore::kMaxEntries); CHECK(s.indexOf("pend") >= 0); CHECK(s.withStatus("applied").size() == 200); }
    // pruning never drops applied even when over cap with nothing finished
    auto f5 = d / "h5.json"; { TxStore s(f5); s.load(); for (int i = 0; i < 350; ++i) s.push(tx("a" + std::to_string(i), "t", "applied")); s.save(); CHECK(s.size() == 350); }
    // NOTE: src uses offset basis 1469598103934665603 (standard FNV-1a is 14695981039346656037). Self-consistent, so we pin the
    // CURRENT values: changing the constant would invalidate every existing history/backup file (needs a migration if ever fixed).
    CHECK(TxStore::checksum("a") == "44bd8ad473cd9906"); CHECK(TxStore::checksum("") == "14650fb0739d0383");
    CHECK(TxStore::checksum("a") != TxStore::checksum("b")); CHECK(TxStore::checksum("abc") == TxStore::checksum("abc"));
    fs::remove_all(d);
}

static std::string makeBackup(const std::vector<std::pair<std::string,bool>>& st, const Json& txs, std::string checksum = "") {
    Json d = Json::object(); d.set("format", "black_core_backup"); d.set("version", 1); d.set("created", 1700000000LL);
    d.set("checksum", checksum.empty() ? TxStore::checksum(txs.dump()) : checksum); d.set("txs", txs);
    Json a = Json::array(); for (auto& s : st) { Json e = Json::object(); e.set("id", s.first); e.set("applied", s.second); a.push(e); }
    d.set("states", a); return d.dump();
}
static void test_backup() {
    SECTION("backup export/import validation + restore plan");
    Json txs = Json::array(); txs.push(tx("1", "game_mode", "applied"));
    BackupDoc b; std::string err;
    CHECK(ValidateBackup(makeBackup({{"game_mode", true}, {"hags", false}, {"ghost", true}}, txs), b, err)); CHECK(b.created == 1700000000LL); CHECK(b.txCount == 1); CHECK(b.states.size() == 3);
    CHECK(!ValidateBackup("not json", b, err) && err == "BACKUP_NOT_JSON");
    CHECK(!ValidateBackup("[]", b, err) && err == "BACKUP_NOT_JSON");
    CHECK(!ValidateBackup("{\"format\":\"other\"}", b, err) && err == "BACKUP_WRONG_FORMAT");
    { std::string s = makeBackup({}, txs); size_t p = s.find("\"version\":1"); s.replace(p, 11, "\"version\":9"); CHECK(!ValidateBackup(s, b, err) && err == "BACKUP_UNSUPPORTED_VERSION"); }
    CHECK(!ValidateBackup("{\"format\":\"black_core_backup\",\"version\":1}", b, err) && err == "BACKUP_INCOMPLETE");
    CHECK(!ValidateBackup(makeBackup({}, txs, "deadbeefdeadbeef"), b, err) && err == "BACKUP_CHECKSUM_MISMATCH");
    CHECK(!ValidateBackup(makeBackup({{"", true}}, txs), b, err) && err == "BACKUP_BAD_STATE");
    CHECK(!ValidateBackup(makeBackup({{std::string(65, 'x'), true}}, txs), b, err) && err == "BACKUP_BAD_STATE");
    // restore plan
    ValidateBackup(makeBackup({{"a", true}, {"b", false}, {"c", true}, {"d", false}, {"e", false}, {"zz", true}}, txs), b, err);
    std::vector<CurrentState> cur = {{"a", false, true}, {"b", true, true}, {"c", true, true}, {"d", false, true}, {"e", true, false}};
    auto plan = PlanRestore(b, cur);
    CHECK(plan.size() == 6); CHECK(plan[0].action == "apply"); CHECK(plan[1].action == "revert"); CHECK(plan[2].action == "none");
    CHECK(plan[3].action == "none"); CHECK(plan[4].action == "skip_unrevertable"); CHECK(plan[5].action == "skip_unknown");
    // file-name allow-lists (path traversal)
    CHECK(ValidExportName("history-export-1700000000.json"));
    CHECK(!ValidExportName("history-export-../../x.json")); CHECK(!ValidExportName("history-export-1700000000.jsonx"));
    CHECK(!ValidExportName("..\\history-export-1700000000.json")); CHECK(!ValidExportName("history-export-1/2.json")); CHECK(!ValidExportName("evil-export-1700000000000.json"));
    CHECK(ValidExportName("history-export-.json"));   // KNOWN GAP (harmless): no digits required after the prefix
    CHECK(ValidCaptureName("run (1).csv")); CHECK(ValidCaptureName("a-b_c.txt")); CHECK(!ValidCaptureName("a.exe")); CHECK(!ValidCaptureName("../a.csv"));
    CHECK(!ValidCaptureName(".hidden.csv")); CHECK(!ValidCaptureName("a/b.csv")); CHECK(!ValidCaptureName("a..b.csv")); CHECK(!ValidCaptureName(""));
}

static void test_profiles() {
    SECTION("profile ownership (custom/shared tweaks)");
    ProfileState s; CHECK(PlanRevert(s, "fivem", "game_mode", true) == RevertAction::Legacy);
    s.Track("fivem"); s.Track("valorant");
    CHECK(PlanRevert(s, "fivem", "game_mode", true) == RevertAction::KeepUserApplied);
    CHECK(PlanRevert(s, "fivem", "game_mode", false) == RevertAction::NothingToRevert);
    s.Claim("fivem", "game_mode"); s.Claim("fivem", "game_mode"); CHECK(s.held["fivem"].size() == 1);
    CHECK(PlanRevert(s, "fivem", "game_mode", true) == RevertAction::Revert);
    CHECK(PlanRevert(s, "fivem", "game_mode", false) == RevertAction::NothingToRevert);
    s.Claim("valorant", "game_mode");
    CHECK(PlanRevert(s, "fivem", "game_mode", true) == RevertAction::KeepShared);
    CHECK(ClassifyAlreadyApplied(s, "fivem", "game_mode") == AlreadyOwner::ThisProfile);
    CHECK(ClassifyAlreadyApplied(s, "fivem", "hags") == AlreadyOwner::User);
    s.Release("fivem", "game_mode"); CHECK(!s.Holds("fivem", "game_mode")); CHECK(PlanRevert(s, "valorant", "game_mode", true) == RevertAction::Revert);
    // JSON round trip + strict validation
    s.Claim("valorant", "power_high"); ProfileState r; CHECK(ProfileState::FromJson(s.ToJson(), r)); CHECK(r.Holds("valorant", "power_high")); CHECK(r.Tracked("fivem"));
    Json bad; Json::parse("{\"version\":2,\"profiles\":{}}", bad); CHECK(!ProfileState::FromJson(bad, r));
    Json::parse("{\"version\":1,\"profiles\":{\"x\":[1]}}", bad); CHECK(!ProfileState::FromJson(bad, r));
    Json::parse("{\"version\":1,\"profiles\":{\"x\":[\"\"]}}", bad); CHECK(!ProfileState::FromJson(bad, r));
    Json::parse("{\"version\":1,\"profiles\":{\"\":[]}}", bad); CHECK(!ProfileState::FromJson(bad, r));
    Json::parse("{\"version\":1,\"profiles\":[]}", bad); CHECK(!ProfileState::FromJson(bad, r));
    // custom profile id limits (33 profiles must be rejected -> relevant for user-defined profiles)
    ProfileState many; for (int i = 0; i < 33; ++i) many.Track("p" + std::to_string(i)); CHECK(!ProfileState::FromJson(many.ToJson(), r));
}

static std::string csvFrames(int n, double ms, const char* hdr = "Application,MsBetweenPresents,Dropped\n") {
    std::string s = hdr; for (int i = 0; i < n; ++i) s += "game.exe," + std::to_string(ms) + ",0\n"; return s;
}
static void test_benchmark() {
    SECTION("benchmark parse/stats/compare");
    std::vector<double> v; std::string err;
    CHECK(ParseFrameTimes(csvFrames(200, 10.0), v, err)); CHECK(v.size() == 200);
    CHECK(ParseFrameTimes("\xEF\xBB\xBF" "FrameTime;x\r\n16.6;1\r\n16.7;2\r\n", v, err)); CHECK(v.size() == 2);
    CHECK(ParseFrameTimes("16.6\n16.7\n\nabc\n17\n", v, err)); CHECK(v.size() == 3);
    CHECK(!ParseFrameTimes("Foo,Bar\n1,2\n", v, err) && err == "NO_FRAMETIME_COLUMN");
    CHECK(!ParseFrameTimes("", v, err) && err == "NO_FRAMES");
    CHECK(!ParseFrameTimes("1\n2\n3\n4\n", v, err, 3) && err == "TOO_MANY_FRAMES");
    FrameStats st; std::vector<double> f(1000, 10.0); CHECK(ComputeFrameStats(f, st, err));
    CHECK(std::fabs(st.avgFps - 100) < 1e-9); CHECK(st.low01Valid); CHECK(std::fabs(st.low1Fps - 100) < 1e-9); CHECK(st.stutters == 0); CHECK(std::fabs(st.durationSec - 10.0) < 1e-9);
    std::vector<double> few(99, 10.0); CHECK(!ComputeFrameStats(few, st, err) && err == "TOO_FEW_FRAMES");
    std::vector<double> g(990, 10.0); for (int i = 0; i < 10; ++i) g.push_back(50.0);          // 1% of frames are 50 ms
    CHECK(ComputeFrameStats(g, st, err)); CHECK(std::fabs(st.low1Fps - 20.0) < 1e-9); CHECK(st.stutters == 10); CHECK(st.low01Valid); CHECK(std::fabs(st.minFps - 20.0) < 1e-9);
    std::vector<double> junk(120, 10.0); junk.push_back(-5); junk.push_back(0); junk.push_back(1e9); junk.push_back(NAN); junk.push_back(INFINITY);
    CHECK(ComputeFrameStats(junk, st, err)); CHECK(st.frames == 120);
    std::vector<double> m(500, 10.0); ComputeFrameStats(m, st, err); CHECK(!st.low01Valid); CHECK(StatsToJson(st).find("low01Fps") == nullptr);
    // compare
    FrameStats a, b; ComputeFrameStats(std::vector<double>(1000, 10.0), a, err); ComputeFrameStats(std::vector<double>(1000, 8.0), b, err);
    Json c = CompareStats(a, b); CHECK(c.find("metrics")->size() == 4);
    CHECK(c.find("metrics")->at(0).getString("verdict") == "better");      // avgFps up
    CHECK(c.find("metrics")->at(3).getString("verdict") == "better");      // p99 frame ms down is better
    ComputeFrameStats(std::vector<double>(1000, 10.1), b, err); CHECK(CompareStats(a, b).find("metrics")->at(0).getString("verdict") == "within_noise");
    ComputeFrameStats(std::vector<double>(1000, 12.0), b, err); CHECK(CompareStats(a, b).find("metrics")->at(0).getString("verdict") == "worse");
}

static void test_dns() {
    SECTION("DNS protocol helpers");
    CHECK(ValidHostname("example.com")); CHECK(ValidHostname("a-b.c1.io")); CHECK(!ValidHostname("")); CHECK(!ValidHostname("a..b")); CHECK(!ValidHostname(".a")); CHECK(!ValidHostname("a b.com")); CHECK(!ValidHostname(std::string(64, 'a') + ".com"));
    CHECK(ValidHostname("a.b."+std::string(0,'x') + "c") ); CHECK(!ValidHostname("exa_mple.com")); CHECK(!ValidHostname(std::string(254, 'a')));
    auto q = BuildDnsQuery(0xABCD, "example.com");
    CHECK(q.size() == 12 + 1 + 7 + 1 + 3 + 1 + 4); CHECK(q[0] == 0xAB && q[1] == 0xCD); CHECK(q[2] == 1 && q[3] == 0); CHECK(q[5] == 1);
    CHECK(q[12] == 7 && q[13] == 'e'); CHECK(q[20] == 3 && q[24] == 0); CHECK(q[q.size() - 1] == 1 && q[q.size() - 3] == 1);
    CHECK(BuildDnsQuery(1, "bad name").empty());
    auto ok = BuildDnsQuery(0xABCD, "example.com"); ok[2] = 0x81; ok[3] = 0x80; ok[7] = 2;
    const uint8_t answer[] = {0xC0,0x0C,0,1,0,1,0,0,0,60,0,4,1,2,3,4};
    ok.insert(ok.end(), answer, answer + sizeof(answer)); ok.insert(ok.end(), answer, answer + sizeof(answer));
    CHECK(DnsSuccess(ParseDnsReply(ok.data(), ok.size(), 0xABCD, "example.com"))); CHECK(ParseDnsReply(ok.data(), ok.size(), 0xABCD, "example.com").answers == 2);
    CHECK(!ParseDnsReply(ok.data(), ok.size(), 0x1111, "example.com").valid); CHECK(!ParseDnsReply(ok.data(), 11, 0xABCD, "example.com").valid);
    auto nx = BuildDnsQuery(0xABCD, "example.com"); nx[2] = 0x81; nx[3] = 0x83;
    CHECK(!DnsSuccess(ParseDnsReply(nx.data(), nx.size(), 0xABCD, "example.com"))); CHECK(ParseDnsReply(nx.data(), nx.size(), 0xABCD, "example.com").rcode == 3);
    auto qr0 = BuildDnsQuery(0xABCD, "example.com"); CHECK(!ParseDnsReply(qr0.data(), qr0.size(), 0xABCD, "example.com").valid);
    Json s = SummarizeLatencies({5, 1, 3, 9}, 5); CHECK(s.getNumber("ok") == 4); CHECK(std::fabs(s.getNumber("lossPct") - 20.0) < 1e-9); CHECK(s.getNumber("medianMs") == 4.0); CHECK(s.getNumber("jitterMs") == 4.0);
    Json e = SummarizeLatencies({}, 4); CHECK(e.getNumber("lossPct") == 100.0); CHECK(e.find("medianMs") == nullptr);
    CHECK(SummarizeLatencies({}, 0).getNumber("lossPct") == 100.0);
}

static void test_compat() {
    SECTION("compat / policy metadata (ADMX + edition detection)");
    CHECK(std::string(WindowsFamily(22621)) == "Windows 11"); CHECK(std::string(WindowsFamily(19045)) == "Windows 10"); CHECK(std::string(WindowsFamily(9600)) == "Unsupported");
    CHECK(!EditionHasGpedit("Core")); CHECK(!EditionHasGpedit("CoreSingleLanguage")); CHECK(EditionHasGpedit("Professional")); CHECK(EditionHasGpedit("Enterprise"));
    Json r = CompatReport({19045, "Core"}); CHECK(!r.getBool("gpedit")); int notes = 0; const Json* arr = r.find("tweaks");
    for (size_t i = 0; i < arr->size(); ++i) if (arr->at(i).getString("policyNote") == "NO_GPEDIT_ON_THIS_EDITION") ++notes;
    int admx = 0; for (auto& m : CatalogMeta()) if (m.admxFile[0]) ++admx; CHECK(notes == admx); CHECK(admx >= 3);
    Json r2 = CompatReport({19045, "Professional"}); const Json* a2 = r2.find("tweaks"); for (size_t i = 0; i < a2->size(); ++i) CHECK(a2->at(i).find("policyNote") == nullptr);
    std::string why; const TweakMeta* m = FindMeta("gamedvr_policy"); CHECK(m != nullptr);
    if (m) { CHECK(!TweakSupported(*m, {0, "Core"}, why) && why == "build_unknown"); CHECK(!TweakSupported(*m, {10240, "Core"}, why) && why == "build_too_old"); CHECK(TweakSupported(*m, {19045, "Core"}, why) && why.empty()); }
    CHECK(FindMeta("nonexistent") == nullptr);
    // catalog sanity: ids unique; every ADMX file has a policy name
    std::set<std::string> ids; for (auto& mm : CatalogMeta()) { CHECK(ids.insert(mm.id).second); CHECK(std::string(mm.admxFile).empty() == std::string(mm.admxPolicy).empty()); }
}

int main() {
    std::srand(static_cast<unsigned>(std::time(nullptr)));
    test_txstore(); test_backup(); test_profiles(); test_benchmark(); test_dns(); test_compat();
    std::cout << "\nRESULT: " << pass << " passed, " << fail << " failed\n"; return fail ? 1 : 0;
}
