#include "../src/backuplogic.hpp"
#include <cassert>
#include <iostream>
using namespace bc;
static std::string make(const std::string& states) {
  Json txs=Json::array(), d=Json::object(); d.set("format","black_core_backup"); d.set("version",1); d.set("created",1); d.set("txs",txs); d.set("states", Json::array());
  Json st; assert(Json::parse(states,st)); d.set("states",st); d.set("checksum",TxStore::checksum(txs.dump())); return d.dump();
}
int main(){
  BackupDoc b; std::string e;
  assert(ValidateBackup(make("[{\"id\":\"mouse_accel_off\",\"applied\":true}]"),b,e));
  e.clear(); assert(!ValidateBackup(make("[{\"id\":\"../bad\",\"applied\":true}]"),b,e));
  e.clear(); assert(!ValidateBackup(make("[{\"id\":\"mouse_accel_off\",\"applied\":true},{\"id\":\"mouse_accel_off\",\"applied\":false}]"),b,e)); assert(e=="BACKUP_DUPLICATE_STATE");
  e.clear(); assert(!ValidateBackup(make("[{\"id\":\"mouse_accel_off\",\"applied\":1}]"),b,e));
  std::cout << "Backup validation tests passed\n";
}
