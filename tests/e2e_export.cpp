// End-to-end (portable part): PresentMon-style capture -> parse -> stats -> run store (TxStore on disk) -> CSV/JSON export files
#include "../src/txstore.hpp"
#include "../src/benchexport.hpp"
#include <fstream>
#include <random>
using namespace bc; namespace fs = std::filesystem;
static std::string capture(int n, double base, double spike, unsigned seed) {
    std::mt19937 g(seed); std::normal_distribution<double> nd(base, base * 0.05); std::string s = "Application,ProcessID,MsBetweenPresents,Dropped\r\n";
    for (int i = 0; i < n; ++i) { double v = (i % 200 == 199) ? spike : std::max(1.0, nd(g)); s += "game.exe,1234," + std::to_string(v) + ",0\r\n"; } return s;
}
int main(int, char** argv) {
    fs::path d = argv[1]; fs::create_directories(d); TxStore store(d / "benchmarks.json"); store.load(); std::string err;
    struct Spec { const char* id; const char* label; double base, spike; std::vector<std::string> tw; } specs[] = {
        { "run1-1", "baseline", 10.0, 30.0, {} }, { "run2-2", "-after, tuned", 8.5, 22.0, { "game_mode", "gamedvr_user" } }, { "run3-3", "=cmd|' /C calc'!A0", 8.6, 25.0, { "game_mode" } } };
    unsigned seed = 1;
    for (auto& sp : specs) {
        std::vector<double> ms; if (!ParseFrameTimes(capture(3000, sp.base, sp.spike, seed++), ms, err)) return 2;
        FrameStats st; if (!ComputeFrameStats(ms, st, err)) return 3;
        Json r = Json::object(); r.set("tx", sp.id); r.set("status", "finished"); r.set("time", 1700000000LL + seed * 60); r.set("file", "cap.csv"); r.set("label", sp.label); r.set("stats", StatsToJson(st));
        Json tw = Json::array(); for (auto& t : sp.tw) tw.push(Json(t)); r.set("tweaks", tw); store.push(r);
    }
    if (!store.save()) return 4;
    TxStore reload(d / "benchmarks.json"); if (reload.load() != TxStore::LoadResult::Ok || reload.size() != 3) return 5;   // survives a save/load round trip
    Json arr = Json::array(); for (size_t i = 0; i < reload.size(); ++i) arr.push(reload.at(i));
    { std::ofstream f(d / "bench-export-1-1.csv", std::ios::binary); f << RunsToCsv(arr); }
    Json rep; if (!BuildBeforeAfterReport(reload.at(0), reload.at(1), rep, err)) return 6;
    { std::ofstream f(d / "bench-export-1-2.csv", std::ios::binary); f << ReportToCsv(rep); }
    { std::ofstream f(d / "bench-export-1-3.json", std::ios::binary); f << rep.dump(); }
    return 0;
}
