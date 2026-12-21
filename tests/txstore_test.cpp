#include "../src/txstore.hpp"
#include <cassert>
#include <iostream>
using namespace bc; namespace fs = std::filesystem;
static Json tx(const std::string& id, const std::string& tweak, const std::string& st) { Json t = Json::object(); t.set("tx", id); t.set("tweak", tweak); t.set("status", st); t.set("time", 1700000000); return t; }
static void tamper(const fs::path& p) { std::string s; { std::ifstream f(p, std::ios::binary); s.assign(std::istreambuf_iterator<char>(f), {}); } size_t k = s.find("applied"); assert(k != std::string::npos); s[k] = 'X'; std::ofstream o(p, std::ios::binary | std::ios::trunc); o << s; }
int main() {
    fs::path dir = fs::temp_directory_path() / "bc_txstore_test"; fs::remove_all(dir); fs::create_directories(dir); fs::path file = dir / "history.json";
    { TxStore s(file); assert(s.load() == TxStore::LoadResult::Fresh); s.push(tx("a", "game_mode", "applied")); s.push(tx("b", "hags", "pending")); assert(s.save()); }
    { TxStore s(file); assert(s.load() == TxStore::LoadResult::Ok); assert(s.size() == 2); assert(s.findLatest("hags", "pending") == 1); assert(s.setField("b", "error", "x")); assert(s.setField("b", "status", "rolledback")); assert(s.save()); }
    { TxStore s(file); assert(s.load() == TxStore::LoadResult::Ok); assert(s.at(1).getString("status") == "rolledback"); assert(s.at(1).getString("error") == "x"); }
    // tamper main file -> falls back to .bak, damaged file preserved (never overwritten)
    tamper(file);
    { TxStore s(file); auto r = s.load(); assert(r == TxStore::LoadResult::RecoveredFromBackup); assert(s.size() == 2); assert(!s.lastError.empty());
      int aside = 0; for (auto& e : fs::directory_iterator(dir)) if (e.path().filename().string().find(".corrupt-") != std::string::npos) ++aside; assert(aside == 1); }
    // both damaged -> Corrupt, empty list, nothing silently lost
    fs::remove_all(dir); fs::create_directories(dir);
    { TxStore s(file); s.push(tx("a", "game_mode", "applied")); assert(s.save()); s.push(tx("c", "adid_off", "applied")); assert(s.save()); }
    tamper(file); tamper(fs::path(file.string() + ".bak"));
    { TxStore s(file); assert(s.load() == TxStore::LoadResult::Corrupt); assert(s.size() == 0); }
    // legacy v0.2 plain array migrates
    fs::remove_all(dir); fs::create_directories(dir);
    { Json arr = Json::array(); arr.push(tx("l1", "game_mode", "applied")); std::ofstream o(file, std::ios::binary); o << arr.dump(); }
    { TxStore s(file); assert(s.load() == TxStore::LoadResult::MigratedLegacy); assert(s.size() == 1); assert(s.save()); TxStore s2(file); assert(s2.load() == TxStore::LoadResult::Ok); }
    // pruning never drops applied/pending
    fs::remove_all(dir); fs::create_directories(dir);
    { TxStore s(file); s.push(tx("keepA", "game_mode", "applied")); s.push(tx("keepP", "hags", "pending"));
      for (int i = 0; i < 400; ++i) {
          s.push(tx("r" + std::to_string(i), "adid_off", "reverted"));
      }
      assert(s.save());
      assert(s.size() == TxStore::kMaxEntries); assert(s.indexOf("keepA") >= 0 && s.indexOf("keepP") >= 0);
      TxStore s2(file); assert(s2.load() == TxStore::LoadResult::Ok); assert(s2.indexOf("keepA") >= 0); }
    // write-ahead failure reporting
    { TxStore s(dir / "no_such_dir" / "h.json"); s.push(tx("z", "x", "pending")); assert(!s.save()); assert(!s.lastError.empty()); assert(s.popLast() && s.size() == 0); }
    fs::remove_all(dir); std::cout << "txstore tests OK\n"; return 0;
}
