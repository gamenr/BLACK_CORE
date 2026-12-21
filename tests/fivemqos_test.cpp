#include "../src/fivemqos.hpp"
#include <cassert>
#include <iostream>
int main() {
    using namespace bc;
    // exe names that must be accepted: launcher, legacy game exe and EVERY build number
    for (const char* ok : { "FiveM.exe", "fivem.exe", "FIVEM.EXE", "FiveM_GTAProcess.exe", "FiveMGTAProcess.exe", "FiveM_b2189_GTAProcess.exe",
                            "FiveM_b2802_GTAProcess.exe", "FiveM_b3258_GTAProcess.exe", "FiveM_b3570_GTAProcess.exe", "FiveM_b100_GTAProcess.exe",
                            "FIVEM_B2944_GTAPROCESS.EXE", "FiveM_b12345_GTAProcess.exe" })
        assert(IsFivemExeName(ok));
    // must be rejected: other apps, tricks, wrong build tags, path parts, wildcards, extra suffixes
    for (const char* bad : { "", "GTA5.exe", "FiveM", "FiveM.exe.exe", "FiveM.exe ", "xFiveM.exe", "FiveM_b12_GTAProcess.exe", "FiveM_b123456_GTAProcess.exe",
                             "FiveM_bABCD_GTAProcess.exe", "FiveM_b2802GTAProcess.exe", "FiveM_b2802_GTAProcess.exe.bak", "FiveM_*_GTAProcess.exe",
                             "..\\FiveM.exe", "C:\\FiveM\\FiveM.exe", "FiveM_ChromeBrowser.exe", "FiveM_DumpServer.exe", "FiveM_GTAProcess.dll",
                             "FiveM_b2802_GTAProcess.exe\\..\\x.exe", "FiveM_ GTAProcess.exe", "FiveM_b2802__GTAProcess.exe" })
        assert(!IsFivemExeName(bad));
    assert(!IsFivemExeName(std::string(80, 'a') + ".exe"));

    // policy names: carry our prefix, only [A-Za-z0-9_]
    assert(FivemPolicyName("FiveM_b2802_GTAProcess.exe") == "BLACKCORE_FiveM_FiveM_b2802_GTAProcess");
    assert(FivemPolicyName("FiveM.exe") == "BLACKCORE_FiveM_FiveM");
    assert(IsOurPolicyName("BLACKCORE_FiveM_FiveM"));
    assert(!IsOurPolicyName("BLACKCORE_FiveM_"));
    assert(!IsOurPolicyName("MyCompanyPolicy"));
    assert(!IsOurPolicyName("BLACKCORE_FiveM_x\\..\\y"));
    assert(!IsOurPolicyName("blackcore_fivem_x"));                          // prefix match is exact: we only own keys we named

    assert(IsAllowedDscp(46) && IsAllowedDscp(34));
    assert(!IsAllowedDscp(0) && !IsAllowedDscp(63) && !IsAllowedDscp(-1) && !IsAllowedDscp(47));

    // registry values: application name + dscp, and the game is NEVER throttled
    const auto v = QosPolicyValues("FiveM_b2802_GTAProcess.exe", 46);
    bool app = false, dscp = false, thr = false;
    for (const auto& kv : v) {
        if (kv.first == "Application Name") app = kv.second == "FiveM_b2802_GTAProcess.exe";
        if (kv.first == "DSCP Value") dscp = kv.second == "46";
        if (kv.first == "Throttle Rate") thr = kv.second == "-1";
    }
    assert(app && dscp && thr && v.size() == 11);

    // optional cap: only whitelisted Mbit/s values, converted to bits/s exactly
    assert(IsAllowedThrottleMbps(0) && IsAllowedThrottleMbps(25) && IsAllowedThrottleMbps(100) && IsAllowedThrottleMbps(200));
    assert(!IsAllowedThrottleMbps(-1) && !IsAllowedThrottleMbps(1) && !IsAllowedThrottleMbps(99) && !IsAllowedThrottleMbps(100000));
    assert(ThrottleBitsPerSecond(100) == 100000000ULL);
    // read-back check: exact when not throttled; when throttled Windows chooses the stored unit, so only "positive number" is required
    auto asVec = [](const std::string& exe, int d, const std::string& thr) { auto x = QosPolicyValues(exe, d); for (auto& kv : x) if (kv.first == "Throttle Rate") kv.second = thr; return x; };
    assert(QosValuesMatch(asVec("FiveM.exe", 46, "-1"), "FiveM.exe", 46, false));
    assert(!QosValuesMatch(asVec("FiveM.exe", 46, "12500"), "FiveM.exe", 46, false));       // a cap appeared although none was requested
    assert(QosValuesMatch(asVec("FiveM.exe", 46, "12500"), "FiveM.exe", 46, true));
    assert(!QosValuesMatch(asVec("FiveM.exe", 46, "-1"), "FiveM.exe", 46, true));            // cap requested but not stored
    assert(!QosValuesMatch(asVec("FiveM.exe", 46, "0"), "FiveM.exe", 46, true));
    assert(!QosValuesMatch(asVec("FiveM.exe", 46, "12x"), "FiveM.exe", 46, true));
    assert(!QosValuesMatch(asVec("FiveM.exe", 34, "-1"), "FiveM.exe", 46, false));           // wrong DSCP
    assert(!QosValuesMatch(asVec("Other.exe", 46, "-1"), "FiveM.exe", 46, false));           // wrong exe
    assert(!QosValuesMatch({}, "FiveM.exe", 46, false));

    // discovered names: invalid entries dropped, case-insensitive dedupe, stable order
    const auto f = FilterFivemExeNames({ "FiveM_b3258_GTAProcess.exe", "notepad.exe", "fivem_b3258_gtaprocess.exe", "FiveM.exe", "FiveM_b2802_GTAProcess.exe", "x\\FiveM.exe" });
    assert(f.size() == 3);
    assert(f[0] == "FiveM.exe" && f[1] == "FiveM_b2802_GTAProcess.exe" && f[2] == "FiveM_b3258_GTAProcess.exe");
    assert(FilterFivemExeNames({}).empty());
    std::cout << "fivem qos logic tests passed\n";
}
