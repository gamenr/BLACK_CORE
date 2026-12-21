// FiveM QoS (DSCP) policy engine.
//   * Discovers the real FiveM executables from the file system (install folder) and from running processes,
//     so EVERY game build (FiveM_bNNNN_GTAProcess.exe) is covered without a hard-coded list.
//   * Writes one Windows policy-based-QoS policy per discovered exe under
//       HKLM\SOFTWARE\Policies\Microsoft\Windows\QoS\BLACKCORE_FiveM_<exe>
//     (the same keys Group Policy "Policy-based QoS" uses). Only the DSCP marking is set; Throttle Rate stays -1 (never caps the game).
//   * Write-ahead restore point -> write -> read-back verify -> automatic rollback on failure -> reversible.
//   * Never touches a QoS policy that BLACK//CORE did not create.
#include "network.hpp"
#include "util.hpp"
#include "fivemqos.hpp"
#include <tlhelp32.h>
#include <cstdlib>
#include <algorithm>
#include <map>
#include <set>
#include <vector>
#include <string>

namespace bc { namespace {

const wchar_t* kQosBase = L"SOFTWARE\\Policies\\Microsoft\\Windows\\QoS";

struct FoundExe { std::string exe; std::wstring dir; bool running = false; };
struct OwnedPolicy { std::string name, app; };
using ValueMap = std::map<std::string, std::string>;

std::wstring PolicyPath(const std::string& name) { return std::wstring(kQosBase) + L"\\" + Widen(name); }
std::wstring StatePath() { return SubDir(L"network") + L"\\restore-fivemqos.json"; }

std::wstring LocalAppData() {
    wchar_t* p = nullptr; std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)) && p) r = p;
    if (p) CoTaskMemFree(p);
    return r;
}
bool DirExists(const std::wstring& d) {
    const DWORD a = GetFileAttributesW(d.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) && !(a & FILE_ATTRIBUTE_REPARSE_POINT);
}

// ---- discovery ----
void ScanDir(const std::wstring& dir, std::vector<FoundExe>& out) {
    if (!DirExists(dir)) return;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"\\*.exe").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;   // regular files only
        const std::string name = Narrow(fd.cFileName);
        if (!IsFivemExeName(name)) continue;
        out.push_back({ name, dir, false });
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

// Directories of currently running FiveM processes (covers custom install paths). Only names passing IsFivemExeName count.
void RunningDirs(std::vector<std::wstring>& dirs, std::set<std::string>& runningLower) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe{}; pe.dwSize = sizeof pe;
    if (Process32FirstW(snap, &pe)) {
        do {
            const std::string name = Narrow(pe.szExeFile);
            if (!IsFivemExeName(name)) continue;
            runningLower.insert(QosLower(name));
            HANDLE ph = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            if (!ph) continue;
            wchar_t buf[MAX_PATH * 2]{}; DWORD n = static_cast<DWORD>(std::size(buf));
            if (QueryFullProcessImageNameW(ph, 0, buf, &n)) {
                std::wstring full(buf, n); const size_t slash = full.find_last_of(L'\\');
                if (slash != std::wstring::npos) dirs.push_back(full.substr(0, slash));
            }
            CloseHandle(ph);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
}

std::vector<FoundExe> DiscoverFivem() {
    std::vector<std::wstring> dirs; std::set<std::string> running;
    const std::wstring base = LocalAppData();
    if (!base.empty()) { dirs.push_back(base + L"\\FiveM"); dirs.push_back(base + L"\\FiveM\\FiveM.app"); }
    std::vector<std::wstring> runDirs; RunningDirs(runDirs, running);
    for (const auto& d : runDirs) { dirs.push_back(d); dirs.push_back(d + L"\\FiveM.app"); }
    std::vector<FoundExe> all;
    for (const auto& d : dirs) ScanDir(d, all);
    // one entry per exe name (policy matches by name, so a second copy in another folder needs no second policy)
    std::vector<FoundExe> out; std::set<std::string> seen;
    for (auto& f : all) {
        const std::string l = QosLower(f.exe);
        if (!seen.insert(l).second) continue;
        f.running = running.count(l) != 0;
        out.push_back(f);
    }
    std::sort(out.begin(), out.end(), [](const FoundExe& a, const FoundExe& b) { return QosLower(a.exe) < QosLower(b.exe); });
    return out;
}

// ---- registry ----
bool ReadPolicy(const std::string& name, ValueMap& vals) {      // true = key exists
    vals.clear(); HKEY h = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, PolicyPath(name).c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &h) != ERROR_SUCCESS) return false;
    for (DWORD i = 0;; ++i) {
        wchar_t vn[256]{}; DWORD vnLen = static_cast<DWORD>(std::size(vn)), type = 0; BYTE data[1024]{}; DWORD dLen = sizeof data;
        const LONG r = RegEnumValueW(h, i, vn, &vnLen, nullptr, &type, data, &dLen);
        if (r == ERROR_NO_MORE_ITEMS) break;
        if (r != ERROR_SUCCESS) continue;
        if (type == REG_SZ && dLen >= sizeof(wchar_t)) vals[Narrow(vn)] = Narrow(std::wstring(reinterpret_cast<wchar_t*>(data), dLen / sizeof(wchar_t) - 1));
        else vals[Narrow(vn)] = "";
    }
    RegCloseKey(h); return true;
}
bool WritePolicy(const std::string& name, const std::string& exe, int dscp) {
    HKEY h = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, PolicyPath(name).c_str(), 0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &h, nullptr) != ERROR_SUCCESS) return false;
    bool ok = true;
    for (const auto& kv : QosPolicyValues(exe, dscp)) {
        const std::wstring vn = Widen(kv.first), vv = Widen(kv.second);
        if (RegSetValueExW(h, vn.c_str(), 0, REG_SZ, reinterpret_cast<const BYTE*>(vv.c_str()), static_cast<DWORD>((vv.size() + 1) * sizeof(wchar_t))) != ERROR_SUCCESS) { ok = false; break; }
    }
    RegCloseKey(h); return ok;
}
bool DeletePolicy(const std::string& name) {
    if (!IsOurPolicyName(name)) return false;                        // hard guard: never delete anything we did not name
    const LONG r = RegDeleteKeyExW(HKEY_LOCAL_MACHINE, PolicyPath(name).c_str(), KEY_WOW64_64KEY, 0);
    return r == ERROR_SUCCESS || r == ERROR_FILE_NOT_FOUND;
}
bool MatchesExpected(const ValueMap& v, const std::string& exe, int dscp, bool throttled) {
    return QosValuesMatch(std::vector<std::pair<std::string, std::string>>(v.begin(), v.end()), exe, dscp, throttled);
}

// Creates the policy through Windows' own New-NetQosPolicy so the cap is stored in the unit Windows expects (bits/s on the cmdlet).
// Only validated values reach the command line: policy name (our prefix, [A-Za-z0-9_]), exe name (IsFivemExeName) and integers.
bool RunPowerShell(const std::wstring& script, DWORD timeoutMs) {
    wchar_t systemDir[MAX_PATH]{}; const UINT n = GetSystemDirectoryW(systemDir, MAX_PATH);
    if (!n || n >= MAX_PATH) return false;
    const std::wstring exe = std::wstring(systemDir) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    std::wstring cmd = L"\"" + exe + L"\" -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \"" + script + L"\"";
    STARTUPINFOW si{}; si.cb = sizeof si; si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
    const DWORD wait = WaitForSingleObject(pi.hProcess, timeoutMs);
    if (wait == WAIT_TIMEOUT) { TerminateProcess(pi.hProcess, ERROR_TIMEOUT); WaitForSingleObject(pi.hProcess, 2000); }
    DWORD code = 1; GetExitCodeProcess(pi.hProcess, &code); CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return wait == WAIT_OBJECT_0 && code == 0;
}
bool CreateThrottledPolicy(const std::string& name, const std::string& exe, int dscp, int mbps) {
    if (!IsOurPolicyName(name) || !IsFivemExeName(exe) || !IsAllowedDscp(dscp) || !IsAllowedThrottleMbps(mbps) || mbps == 0) return false;
    const std::wstring n = Widen(name), e = Widen(exe);
    const std::wstring script = L"$ErrorActionPreference='Stop'; Remove-NetQosPolicy -Name '" + n + L"' -Confirm:$false -ErrorAction SilentlyContinue; "
        L"New-NetQosPolicy -Name '" + n + L"' -AppPathNameMatchCondition '" + e + L"' -DSCPAction " + std::to_wstring(dscp) +
        L" -ThrottleRateActionBitsPerSecond " + std::to_wstring(ThrottleBitsPerSecond(mbps)) + L" -NetworkProfile All | Out-Null";
    return RunPowerShell(script, 30000);
}

// ---- restore point (also the ownership record) ----
struct State { int dscp = 0; int throttleMbps = 0; std::vector<OwnedPolicy> owned; };
bool LoadState(State& st) {
    std::string raw; if (!ReadFileText(StatePath(), raw)) return false;
    Json d; if (!Json::parse(raw, d, 64 * 1024) || !d.isObject() || d.getString("action") != "fivemqos") return false;
    const Json* arr = d.find("policies"); if (!arr || !arr->isArray() || arr->size() > 64) return false;
    st.dscp = static_cast<int>(d.getNumber("dscp")); st.throttleMbps = static_cast<int>(d.getNumber("throttleMbps"));
    if (!IsAllowedDscp(st.dscp) || !IsAllowedThrottleMbps(st.throttleMbps)) return false;
    for (size_t i = 0; i < arr->size(); ++i) {
        const Json& p = arr->at(i); const std::string n = p.getString("name"), a = p.getString("app");
        if (!IsOurPolicyName(n) || !IsFivemExeName(a) || FivemPolicyName(a) != n) return false;      // tampered file: refuse, never guess
        st.owned.push_back({ n, a });
    }
    return true;
}
bool SaveState(const State& st) {
    Json d = Json::object(), arr = Json::array();
    d.set("action", "fivemqos"); d.set("version", 1); d.set("dscp", st.dscp); d.set("throttleMbps", st.throttleMbps); d.set("time", static_cast<long long>(std::time(nullptr)));
    for (const auto& p : st.owned) { Json o = Json::object(); o.set("name", p.name); o.set("app", p.app); arr.push(o); }
    d.set("policies", arr);
    return WriteFileAtomic(StatePath(), d.dump());
}
bool IsOwned(const State& st, const std::string& name) {
    return std::any_of(st.owned.begin(), st.owned.end(), [&](const OwnedPolicy& p) { return p.name == name; });
}
} // namespace

Json Net_FivemQosStatus() {
    Json out = Json::object(), items = Json::array();
    State st; const bool haveState = LoadState(st);
    for (const auto& f : DiscoverFivem()) {
        const std::string name = FivemPolicyName(f.exe); ValueMap v; const bool exists = ReadPolicy(name, v);
        const char* state = !exists ? "not_applied" : IsOwned(st, name) ? (MatchesExpected(v, f.exe, st.dscp, st.throttleMbps > 0) ? "applied" : "changed_externally") : "foreign_policy";
        Json o = Json::object(); o.set("exe", f.exe); o.set("folder", Narrow(f.dir)); o.set("running", f.running); o.set("policy", name); o.set("state", state);
        items.push(o);
    }
    // policies we own whose exe is no longer found on disk (e.g. an old build was deleted): still listed so they can be removed
    Json stale = Json::array();
    for (const auto& p : st.owned) {
        bool found = false; for (size_t i = 0; i < items.size(); ++i) if (items.at(i).getString("policy") == p.name) found = true;
        if (!found) { ValueMap v; if (ReadPolicy(p.name, v)) { Json o = Json::object(); o.set("exe", p.app); o.set("policy", p.name); stale.push(o); } }
    }
    out.set("discovered", items); out.set("stale", stale);
    out.set("hasRestorePoint", haveState); out.set("dscp", haveState ? st.dscp : 46); out.set("throttleMbps", haveState ? st.throttleMbps : 0);
    out.set("allowedThrottleMbps", [] { Json a = Json::array(); for (int m : { 0, 25, 50, 100, 200 }) a.push(Json(m)); return a; }());
    out.set("allowedDscp", [] { Json a = Json::array(); a.push(Json(46)); a.push(Json(34)); return a; }());
    out.set("elevated", IsElevated());
    out.set("scope", "Marks (DSCP) the network packets of the listed FiveM executables. Optional cap applies to data SENT by the listed FiveM executables only. Does not change the TCP stack.");
    return out;
}

Json Net_FivemQosApply(const Json& args, std::string& err) {
    if (!IsElevated()) { err = "NEEDS_ADMIN"; return Json(); }
    const int dscp = static_cast<int>(args.getNumber("dscp", 46));
    if (!IsAllowedDscp(dscp)) { err = "QOS_DSCP_INVALID"; return Json(); }
    const int throttle = static_cast<int>(args.getNumber("throttleMbps", 0));
    if (!IsAllowedThrottleMbps(throttle)) { err = "QOS_THROTTLE_INVALID"; return Json(); }
    const std::vector<FoundExe> found = DiscoverFivem();
    if (found.empty()) { err = "FIVEM_NOT_FOUND"; return Json(); }

    State before; const bool hadState = LoadState(before);
    State plan = hadState ? before : State(); plan.dscp = dscp; plan.throttleMbps = throttle;
    struct Prev { std::string name; bool existed; ValueMap vals; };
    std::vector<Prev> prevs; std::vector<std::pair<std::string, std::string>> todo; Json skipped = Json::array();
    for (const auto& f : found) {
        const std::string name = FivemPolicyName(f.exe); ValueMap v; const bool exists = ReadPolicy(name, v);
        if (exists && !IsOwned(before, name)) { Json s = Json::object(); s.set("exe", f.exe); s.set("reason", "foreign_policy_with_same_name"); skipped.push(s); continue; }   // never overwrite what we do not own
        prevs.push_back({ name, exists, v }); todo.emplace_back(name, f.exe);
        if (!IsOwned(plan, name)) plan.owned.push_back({ name, f.exe });
    }
    if (todo.empty()) { err = "NO_APPLICABLE_POLICY"; return Json(); }

    if (!SaveState(plan)) { err = "RESTORE_POINT_WRITE_FAILED"; return Json(); }        // write-ahead: a crash mid-way is still cleanable
    auto rollback = [&]() {
        bool ok = true;
        for (const auto& p : prevs) {
            if (!p.existed) ok = DeletePolicy(p.name) && ok;
            else {   // put back exactly the values that were there before (we only ever overwrite keys we own)
                ok = DeletePolicy(p.name) && ok;
                HKEY h = nullptr;
                if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, PolicyPath(p.name).c_str(), 0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &h, nullptr) != ERROR_SUCCESS) { ok = false; continue; }
                for (const auto& kv : p.vals) { const std::wstring vn = Widen(kv.first), vv = Widen(kv.second); if (RegSetValueExW(h, vn.c_str(), 0, REG_SZ, reinterpret_cast<const BYTE*>(vv.c_str()), static_cast<DWORD>((vv.size() + 1) * sizeof(wchar_t))) != ERROR_SUCCESS) ok = false; }
                RegCloseKey(h);
            }
        }
        if (hadState) ok = SaveState(before) && ok; else DeleteFileW(StatePath().c_str());
        return ok;
    };
    for (const auto& t : todo) {
        const bool wrote = throttle > 0 ? CreateThrottledPolicy(t.first, t.second, dscp, throttle) : WritePolicy(t.first, t.second, dscp);
        if (!wrote) { err = rollback() ? "QOS_APPLY_FAILED_ROLLED_BACK" : "QOS_APPLY_FAILED_ROLLBACK_FAILED"; return Json(); }
        ValueMap v; if (!ReadPolicy(t.first, v) || !MatchesExpected(v, t.second, dscp, throttle > 0)) { err = rollback() ? "QOS_VERIFY_FAILED_ROLLED_BACK" : "QOS_VERIFY_FAILED_ROLLBACK_FAILED"; return Json(); }
    }
    Json applied = Json::array(); for (const auto& t : todo) applied.push(Json(t.second));
    Json out = Json::object(); out.set("applied", applied); out.set("skipped", skipped); out.set("dscp", dscp); out.set("throttleMbps", throttle); out.set("verified", true);
    out.set("restorePoint", Narrow(StatePath())); out.set("needsPolicyRefresh", true);
    Log("fivem_qos_applied", std::to_string(todo.size()) + " policies, dscp " + std::to_string(dscp));
    return out;
}

Json Net_FivemQosRestore(std::string& err) {
    if (!IsElevated()) { err = "NEEDS_ADMIN"; return Json(); }
    State st; if (!LoadState(st)) { err = "QOS_RESTORE_POINT_NOT_FOUND"; return Json(); }
    State remaining; remaining.dscp = st.dscp; int removed = 0, kept = 0, failed = 0;
    for (const auto& p : st.owned) {
        ValueMap v; if (!ReadPolicy(p.name, v)) continue;                                // already gone
        const auto app = v.find("Application Name");
        if (app == v.end() || QosLower(app->second) != QosLower(p.app)) { ++kept; continue; }   // someone re-purposed the key: leave it alone
        if (DeletePolicy(p.name) && !ReadPolicy(p.name, v)) ++removed; else { ++failed; remaining.owned.push_back(p); }
    }
    if (failed == 0) DeleteFileW(StatePath().c_str()); else SaveState(remaining);    // keep the record of what is still ours
    if (failed) { err = "QOS_RESTORE_PARTIAL"; return Json(); }
    Json out = Json::object(); out.set("removed", removed); out.set("keptNotOurs", kept); out.set("restored", true);
    Log("fivem_qos_restored", std::to_string(removed) + " removed");
    return out;
}

} // namespace bc
