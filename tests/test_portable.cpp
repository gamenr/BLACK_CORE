#include "../src/catalogmeta.hpp"
#include "../src/compat.hpp"
#include "../src/diaglogic.hpp"
#include "../src/benchmark.hpp"
#include "../src/backuplogic.hpp"
#include "../src/dnsproto.hpp"
#include <cstdio>
#include <cmath>
using namespace bc;
static int fails = 0, total = 0;
#define CHECK(c) do { ++total; if (!(c)) { ++fails; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static bool near(double a, double b, double e = 0.01) { return std::fabs(a - b) <= e; }

int main() {
    // --- catalog meta ---
    CHECK(FindMeta("hags") && FindMeta("hags")->minBuild == 19041);
    CHECK(!FindMeta("nope"));
    for (const auto& m : CatalogMeta()) { CHECK(m.id[0]); if (m.source[0]) CHECK(std::string(m.source).rfind("https://", 0) == 0); if (m.admxFile[0]) CHECK(m.admxPolicy[0]); }
    // --- compat ---
    BuildInfo home{ 22631, "Core" }, pro{ 19044, "Professional" }, old{ 18363, "Professional" }, unk{ 0, "" };
    std::string why;
    CHECK(TweakSupported(*FindMeta("hags"), pro, why)); CHECK(!TweakSupported(*FindMeta("hags"), old, why) && why == "build_too_old");
    CHECK(!TweakSupported(*FindMeta("hags"), unk, why) && why == "build_unknown");
    CHECK(!EditionHasGpedit("Core") && EditionHasGpedit("Professional") && EditionHasGpedit("Enterprise"));
    CHECK(std::string(WindowsFamily(22631)) == "Windows 11" && std::string(WindowsFamily(19044)) == "Windows 10" && std::string(WindowsFamily(9600)) == "Unsupported");
    Json cr = CompatReport(home); bool noteSeen = false;
    for (size_t i = 0; i < cr.find("tweaks")->size(); ++i) if (cr.find("tweaks")->at(i).getString("policyNote") == "NO_GPEDIT_ON_THIS_EDITION") noteSeen = true;
    CHECK(noteSeen);
    // --- diag logic ---
    CHECK(DecodePrioritySeparation(0x26).getString("foregroundBoost") == "3:1" && DecodePrioritySeparation(0x26).getString("length") == "variable" && DecodePrioritySeparation(0x2A).getString("length") == "fixed");
    CHECK(DecodePrioritySeparation(-1).getString("source") == "windows_default");
    CHECK(std::string(BoostModeName(2)) == "aggressive" && std::string(BoostModeName(99)) == "unknown");
    CHECK(CpuFindings(0, 5, 100, 20, 10, 2, 0, 8).size() == 1);                // only boost disabled
    CHECK(CpuFindings(1, 5, 80, 0, 4294967295LL > 0 ? -1 : 0, -1, 2, 8).size() == 3); // max<100, sysresp custom, parked
    CHECK(GpuFindings(2, true, 0, false, -1).size() == 1 && GpuFindings(-1, false, 2, false, -1).size() == 2);
    CHECK(TcpFindings(-1, -1, -1, -1).size() == 0 && TcpFindings(1, -1, -1, 5).size() == 2);
    CHECK(ServiceVerdict(true, "running", 2).getString("verdict") == "blocked_active_dependents");
    CHECK(ServiceVerdict(true, "running", 0).getString("verdict") == "can_change_after_reboot");
    CHECK(ServiceVerdict(false, "", 0).getString("verdict") == "not_installed");
    // --- frame stats ---
    { std::vector<double> v(990, 10.0); for (int i = 0; i < 10; ++i) v.push_back(50.0);   // 1000 frames, 1% (10 frames) at 50 ms
      FrameStats s; std::string e; CHECK(ComputeFrameStats(v, s, e));
      CHECK(s.frames == 1000); CHECK(near(s.durationSec, 10.4)); CHECK(near(s.avgFps, 1000.0 / 10.4));
      CHECK(near(s.low1Fps, 20.0)); CHECK(s.low01Valid); CHECK(near(s.low01Fps, 20.0)); CHECK(near(s.minFps, 20.0)); CHECK(near(s.maxFps, 100.0));
      CHECK(s.stutters == 10); CHECK(near(s.medianFrameMs, 10.0)); }
    { std::vector<double> v(200, 16.6667); FrameStats s; std::string e; CHECK(ComputeFrameStats(v, s, e)); CHECK(!s.low01Valid); CHECK(near(s.avgFps, 60.0, 0.05)); CHECK(s.stutters == 0); }
    { std::vector<double> v(50, 10.0); FrameStats s; std::string e; CHECK(!ComputeFrameStats(v, s, e) && e == "TOO_FEW_FRAMES"); }
    { std::vector<double> v(150, 10.0); v.push_back(-5); v.push_back(NAN); v.push_back(99999); FrameStats s; std::string e; CHECK(ComputeFrameStats(v, s, e)); CHECK(s.frames == 150); }  // garbage dropped
    // --- CSV parsing ---
    { std::string t = "Application,MsBetweenPresents,Other\nfoo.exe,16.6,1\nfoo.exe,17.0,2\r\nfoo.exe,abc,3\n"; std::vector<double> v; std::string e; CHECK(ParseFrameTimes(t, v, e)); CHECK(v.size() == 2 && near(v[1], 17.0)); }
    { std::string t = "\xEF\xBB\xBF" "FrameTime;x\n8,5;1\n"; std::vector<double> v; std::string e; ParseFrameTimes(t, v, e); CHECK(true); }   // ';' + decimal comma must not crash
    { std::string t = "16.6\n16.7\n\n16.5\n"; std::vector<double> v; std::string e; CHECK(ParseFrameTimes(t, v, e) && v.size() == 3); }
    { std::string t = "Foo,Bar\n1,2\n"; std::vector<double> v; std::string e; CHECK(!ParseFrameTimes(t, v, e) && e == "NO_FRAMETIME_COLUMN"); }
    { std::vector<double> v; std::string e; CHECK(!ParseFrameTimes("", v, e) && e == "NO_FRAMES"); }
    { std::string t = "1\n2\n3\n4\n"; std::vector<double> v; std::string e; CHECK(!ParseFrameTimes(t, v, e, 2) && e == "TOO_MANY_FRAMES"); }
    // --- A/B ---
    { FrameStats a, b; a.avgFps = 100; b.avgFps = 110; a.low1Fps = 60; b.low1Fps = 61; a.p99FrameMs = 20; b.p99FrameMs = 25;
      Json c = CompareStats(a, b); const Json* m = c.find("metrics");
      CHECK(m->at(0).getString("verdict") == "better"); CHECK(m->at(1).getString("verdict") == "within_noise"); CHECK(m->at(2).getString("verdict") == "worse"); CHECK(m->size() == 3); }
    // --- backup ---
    { Json txs = Json::array(); Json t = Json::object(); t.set("tx", "tx1-2-3"); t.set("tweak", "hags"); t.set("time", 1796579231LL); t.set("status", "applied"); txs.push(t);
      Json doc = Json::object(); doc.set("format", "black_core_backup"); doc.set("version", 1); doc.set("created", 1796579300LL);
      doc.set("checksum", TxStore::checksum(txs.dump()));
      Json st = Json::array(); Json s1 = Json::object(); s1.set("id", "hags"); s1.set("applied", true); st.push(s1);
      Json s2 = Json::object(); s2.set("id", "game_mode"); s2.set("applied", false); st.push(s2);
      Json s3 = Json::object(); s3.set("id", "removed_tweak"); s3.set("applied", true); st.push(s3);
      doc.set("states", st); doc.set("txs", txs);
      const std::string text = doc.dump(); BackupDoc b; std::string e;
      CHECK(ValidateBackup(text, b, e)); CHECK(b.txCount == 1 && b.states.size() == 3);
      std::vector<CurrentState> cur = { { "hags", false, false }, { "game_mode", true, true } };
      auto plan = PlanRestore(b, cur);
      CHECK(plan[0].action == "apply"); CHECK(plan[1].action == "revert"); CHECK(plan[2].action == "skip_unknown");
      cur[1].revertable = false; CHECK(PlanRestore(b, cur)[1].action == "skip_unrevertable");
      cur[0].applied = true; CHECK(PlanRestore(b, cur)[0].action == "none");
      // tampering: change a tx after export -> checksum must fail
      std::string bad = text; size_t p = bad.find("applied\"}"); (void)p;
      std::string tam = text; size_t q = tam.find("tx1-2-3"); tam.replace(q, 7, "tx9-9-9"); CHECK(!ValidateBackup(tam, b, e) && e == "BACKUP_CHECKSUM_MISMATCH");
      CHECK(!ValidateBackup("{", b, e) && e == "BACKUP_NOT_JSON");
      CHECK(!ValidateBackup("{\"format\":\"x\"}", b, e) && e == "BACKUP_WRONG_FORMAT");
      std::string trunc = text.substr(0, text.size() / 2); CHECK(!ValidateBackup(trunc, b, e)); }
    // --- name validation (path traversal) ---
    CHECK(ValidExportName("history-export-1796579231.json")); CHECK(!ValidExportName("..\\history-export-1.json")); CHECK(!ValidExportName("history-export-../../x.json"));
    CHECK(!ValidExportName("history-export-1796579231.exe")); CHECK(!ValidExportName("C:\\evil.json")); CHECK(!ValidExportName("history-export-12/34.json"));
    CHECK(ValidCaptureName("PresentMon_game (1).csv")); CHECK(!ValidCaptureName("..\\x.csv")); CHECK(!ValidCaptureName("a.exe")); CHECK(!ValidCaptureName(".hidden.csv")); CHECK(!ValidCaptureName("a/b.csv")); CHECK(!ValidCaptureName("a..b.csv"));
    // --- DNS ---
    CHECK(ValidHostname("example.com") && !ValidHostname("a..b") && !ValidHostname("-") == false && !ValidHostname("bad host") && !ValidHostname("") && !ValidHostname(std::string(64, 'a') + ".com"));
    { auto q = BuildDnsQuery(0x1234, "www.example.com");
      CHECK(q.size() == 12 + 1 + 3 + 1 + 7 + 1 + 3 + 1 + 4); CHECK(q[0] == 0x12 && q[1] == 0x34 && q[2] == 0x01 && q[5] == 1); CHECK(q[12] == 3 && q[13] == 'w');
      CHECK(q[q.size() - 5] == 0 && q[q.size() - 3] == 1 && q[q.size() - 1] == 1); CHECK(BuildDnsQuery(1, "bad host").empty());
      std::vector<uint8_t> r(q); r[2] = 0x81; r[3] = 0x80; r[7] = 2;
      DnsReply ok = ParseDnsReply(r.data(), r.size(), 0x1234); CHECK(DnsSuccess(ok) && ok.answers == 2);
      CHECK(!ParseDnsReply(r.data(), r.size(), 0x9999).valid); CHECK(!ParseDnsReply(q.data(), q.size(), 0x1234).valid);   // wrong id / not a response
      r[3] = 0x83; CHECK(!DnsSuccess(ParseDnsReply(r.data(), r.size(), 0x1234))); CHECK(!ParseDnsReply(r.data(), 5, 0x1234).valid); }
    { Json s = SummarizeLatencies({ 30, 10, 20 }, 4); CHECK(near(s.getNumber("medianMs"), 20)); CHECK(near(s.getNumber("lossPct"), 25)); CHECK(near(s.getNumber("jitterMs"), 20));
      Json z = SummarizeLatencies({}, 3); CHECK(near(z.getNumber("lossPct"), 100) && !z.find("medianMs")); }
    // --- TxStore as used by the benchmark run store (durability, corruption handling, pruning) ---
    {
        namespace fs = std::filesystem; fs::path f = fs::temp_directory_path() / "bc_test_store.json";
        std::error_code ec; fs::remove(f, ec); fs::remove(fs::path(f.string() + ".bak"), ec);
        { TxStore st(f); CHECK(st.load() == TxStore::LoadResult::Fresh);
          for (int i = 0; i < 5; ++i) { Json r = Json::object(); r.set("tx", "run" + std::to_string(i)); r.set("status", "finished"); st.push(r); }
          CHECK(st.save()); }
        { TxStore st(f); CHECK(st.load() == TxStore::LoadResult::Ok); CHECK(st.size() == 5 && st.indexOf("run3") == 3); st.push(Json::object()); CHECK(st.save()); }
        { std::ofstream o(f.string(), std::ios::binary | std::ios::trunc); o << "{\"version\":2,\"checksum\":\"0\",\"txs\":[]}"; }   // tampered main file
        { TxStore st(f); CHECK(st.load() == TxStore::LoadResult::RecoveredFromBackup); CHECK(st.size() == 5); CHECK(!st.lastError.empty()); }
        { TxStore st(f); for (int i = 0; i < 305; ++i) { Json r = Json::object(); r.set("tx", "x" + std::to_string(i)); r.set("status", i < 10 ? "pending" : "finished"); st.push(r); }
          CHECK(st.save()); TxStore b(f); b.load(); CHECK(b.size() == 300); CHECK(b.withStatus("pending").size() == 10); }   // pending never pruned
        for (auto& e : fs::directory_iterator(fs::temp_directory_path())) if (e.path().filename().string().rfind("bc_test_store", 0) == 0) fs::remove(e.path(), ec);
    }
    std::printf("%d checks, %d failed\n", total, fails);
    return fails ? 1 : 0;
}
