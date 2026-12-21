#include "../src/txstore.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
using namespace bc;
namespace fs = std::filesystem;
static void put(const fs::path& p, const std::string& s) { std::ofstream f(p, std::ios::binary|std::ios::trunc); f << s; }
int main() {
  const fs::path root = fs::temp_directory_path() / "blackcore_txstore_safety_test";
  std::error_code ec; fs::remove_all(root, ec); fs::create_directories(root);
  {
    TxStore s(root/"fresh.json"); assert(s.load()==TxStore::LoadResult::Fresh); s.push(Json::object()); assert(s.save());
    assert(s.load()==TxStore::LoadResult::Ok);
  }
  {
    const fs::path f=root/"corrupt.json"; put(f,"not-json");
    TxStore s(f); assert(s.load()==TxStore::LoadResult::Corrupt); assert(!s.writable());
    s.push(Json::object()); assert(!s.save()); assert(fs::exists(f.string()+".corrupt-"+std::to_string(static_cast<long long>(std::time(nullptr)))) || !fs::exists(f));
  }
  {
    const fs::path f=root/"recover.json";
    Json txs=Json::array(); Json d=Json::object(); d.set("version",2); d.set("checksum",TxStore::checksum(txs.dump())); d.set("txs",txs); put(f.string()+".bak",d.dump()); put(f,"broken");
    TxStore s(f); assert(s.load()==TxStore::LoadResult::RecoveredFromBackup); assert(s.writable());
    s.push(Json::object()); assert(s.save()); assert(fs::exists(f));
  }
  {
    const fs::path f=root/"bak-only-bad.json"; put(f.string()+".bak","broken");
    TxStore s(f); assert(s.load()==TxStore::LoadResult::Corrupt); assert(!s.writable()); assert(!s.save());
  }
  fs::remove_all(root, ec); std::cout << "TxStore safety tests passed\n";
}
