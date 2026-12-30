#include "bridge.hpp"
#include "tweaks.hpp"
#include "diagnostics.hpp"
#include "network.hpp"
#include "bench.hpp"
#include "netlog.hpp"
#include "profiles.hpp"
#include <shellapi.h>

namespace bc {

bool Bridge_Sync(const std::string& cmd, const Json& args, Json& data, std::string& err, bool& handled) {
    handled = true;
    // Registry / Group Policy / Services / Compatibility
    if (cmd == "getCatalog")            { data = Tweaks_Catalog(); return true; }
    else if (cmd == "getPolicyCatalog") { data = Tweaks_PolicyCatalog(); return true; }
    else if (cmd == "exportPolicyState") { data = Tweaks_PolicyExport(err); return true; }
    else if (cmd == "importPolicyState") { data = Tweaks_PolicyImport(args.getString("name"), err); return true; }
    else if (cmd == "getCompat")        { data = Diag_Compat(); return true; }
    else if (cmd == "getGpuLive")       { data = Diag_GpuLive(); return true; }
    else if (cmd == "getPingHistory")   { data = NetLog_History(); return true; }
    else if (cmd == "getServices")      { data = Diag_Services(); return true; }
    // Network (long-running monitor and DNS benchmark are async in main.cpp)
    else if (cmd == "getNetwork")       { data = Net_Diagnostics(); return true; }
    else if (cmd == "getNetworkConfig") { data = Net_ConfigSnapshot(); return true; }
    else if (cmd == "applyNetworkConfig") { data = Net_ApplyConfig(args, err); return true; }
    else if (cmd == "restoreNetworkConfig") { data = Net_RestoreConfig(args, err); return true; }
    else if (cmd == "getFivemQos")      { data = Net_FivemQosStatus(); return true; }
    else if (cmd == "applyFivemQos")    { data = Net_FivemQosApply(args, err); return true; }
    else if (cmd == "restoreFivemQos")  { data = Net_FivemQosRestore(err); return true; }
    else if (cmd == "networkPathMtu") { data = Net_PathMtu(args, err); return true; }
    // Backup / Recovery
    else if (cmd == "getRecovery")      { data = Tweaks_RecoveryStatus(); return true; }
    else if (cmd == "listBackups")      { data = Backup_List(); return true; }
    else if (cmd == "inspectBackup")    { data = Backup_Inspect(args.getString("name"), err); return true; }
    else if (cmd == "restoreBackup")    { data = Backup_Restore(args.getString("name"), err); return true; }
    // Benchmark
    else if (cmd == "benchCaptures")    { data = Bench_Captures(); return true; }
    else if (cmd == "benchAnalyze")     { data = Bench_Analyze(args.getString("file"), args.getString("label"), err); return true; }
    else if (cmd == "benchRuns")        { data = Bench_Runs(); return true; }
    else if (cmd == "benchCompare")     { data = Bench_Compare(args.getString("a"), args.getString("b"), err); return true; }
    else if (cmd == "benchReport")      { data = Bench_Report(args.getString("a"), args.getString("b"), err); return true; }
    else if (cmd == "benchExport")      { data = Bench_Export(args.getString("format"), args.getString("a"), args.getString("b"), err); return true; }
    else if (cmd == "openCaptures")     { ShellExecuteW(nullptr, L"open", SubDir(L"captures").c_str(), nullptr, nullptr, SW_SHOWNORMAL); data = Json::object(); return true; }
    // Gaming profiles
    else if (cmd == "getProfiles")      { data = Profile_List(); return true; }
    else if (cmd == "previewProfile")   { data = Profile_Preview(args.getString("profile"), args.getBool("optional"), err); return true; }
    else if (cmd == "applyProfile")     { data = Profile_Apply(args.getString("profile"), args.getBool("optional"), err); return true; }
    else if (cmd == "revertProfile")    { data = Profile_Revert(args.getString("profile"), err); return true; }
    else if (cmd == "backupProfile")    { data = Profile_Backup(args.getString("profile"), err); return true; }
    else if (cmd == "listProfileBackups") { data = Profile_BackupList(args.getString("profile"), err); return true; }
    else if (cmd == "restoreProfile")   { data = Profile_Restore(args.getString("profile"), args.getString("name"), err); return true; }
    handled = false; return true;
}

} // namespace bc
