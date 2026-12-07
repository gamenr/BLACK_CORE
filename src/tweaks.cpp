// Transactional tweak engine.
// Flow for every change: Detect -> Snapshot (write-ahead, atomic) -> Apply -> Verify -> Log -> Revert-able.
// The ONLY things this file can modify are the registry values / power plan listed in the static catalog below.
// No string coming from JavaScript is ever used as a registry path, value name or command line.
#include "tweaks.hpp"
#include "txstore.hpp"
#include "catalogmeta.hpp"
#include "backuplogic.hpp"
#include "recommend.hpp"
#include <powrprof.h>
#include <vector>
#include <mutex>
#include <algorithm>
#include <memory>

namespace bc {
namespace {

struct Op {
    HKEY root; const wchar_t* path; const wchar_t* name;
    DWORD type;            // REG_DWORD or REG_SZ
    DWORD dword;           // target for REG_DWORD
    const wchar_t* sz;     // target for REG_SZ (or token for dxMerge)
    bool dxMerge;          // merge "Key=Val;" token into a semicolon-delimited settings string
};
struct SvcOp { const wchar_t* name; DWORD target; };      // target: SERVICE_DISABLED / SERVICE_DEMAND_START ...
struct Tweak {
    const char* id; const char* category; const char* kind;   // kind: "setting" | "policy"
    int risk;                                                  // 0 safe, 1 moderate, 2 risky
    bool reboot; bool power;
    std::vector<Op> ops;
    std::vector<SvcOp> svcs;                                   // service start-type changes (allowlisted names only)
};

constexpr const wchar_t* kDxToken = L"SwapEffectUpgradeEnable=1;";
const GUID kHighPerf = { 0x8c5e7fda, 0xe8bf, 0x4a96, { 0x9a, 0x85, 0xa6, 0xe2, 0x3a, 0x8c, 0x63, 0x5c } };

const std::vector<Tweak>& Catalog() {
    static const std::vector<Tweak> c = {
        // Input preferences: documented per-user Control Panel values only. These alter
        // pointer acceleration / key repeat behaviour; they do NOT claim to reduce hardware latency.
        { "mouse_accel_off", "input", "setting", 0, false, false, {
            { HKEY_CURRENT_USER, L"Control Panel\Mouse", L"MouseSpeed", REG_SZ, 0, L"0", false },
            { HKEY_CURRENT_USER, L"Control Panel\Mouse", L"MouseThreshold1", REG_SZ, 0, L"0", false },
            { HKEY_CURRENT_USER, L"Control Panel\Mouse", L"MouseThreshold2", REG_SZ, 0, L"0", false } } },
        { "kbd_repeat_fast", "input", "setting", 0, false, false, {
            { HKEY_CURRENT_USER, L"Control Panel\Keyboard", L"KeyboardDelay", REG_SZ, 0, L"0", false },
            { HKEY_CURRENT_USER, L"Control Panel\Keyboard", L"KeyboardSpeed", REG_SZ, 0, L"31", false } } },
        { "game_mode", "performance", "setting", 0, false, false, {
            { HKEY_CURRENT_USER, L"Software\\Microsoft\\GameBar", L"AutoGameModeEnabled", REG_DWORD, 1, nullptr, false },
            { HKEY_CURRENT_USER, L"Software\\Microsoft\\GameBar", L"AllowAutoGameMode", REG_DWORD, 1, nullptr, false } } },
        { "power_high", "performance", "setting", 1, false, true, {} },
        { "hags", "graphics", "setting", 1, true, false, {
            { HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"HwSchMode", REG_DWORD, 2, nullptr, false } } },
        { "windowed_opt", "graphics", "setting", 0, false, false, {
            { HKEY_CURRENT_USER, L"Software\\Microsoft\\DirectX\\UserGpuPreferences", L"DirectXUserGlobalSettings", REG_SZ, 0, kDxToken, true } } },
        { "gamedvr_user", "graphics", "setting", 0, false, false, {
            { HKEY_CURRENT_USER, L"System\\GameConfigStore", L"GameDVR_Enabled", REG_DWORD, 0, nullptr, false },
            { HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\GameDVR", L"AppCaptureEnabled", REG_DWORD, 0, nullptr, false } } },
        { "gamedvr_policy", "policy", "policy", 0, false, false, {
            { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\GameDVR", L"AllowGameDVR", REG_DWORD, 0, nullptr, false } } },
        { "bg_apps_policy", "policy", "policy", 1, false, false, {
            { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\AppPrivacy", L"LetAppsRunInBackground", REG_DWORD, 2, nullptr, false } } },
        { "do_http_only", "policy", "policy", 0, false, false, {
            { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\DeliveryOptimization", L"DODownloadMode", REG_DWORD, 0, nullptr, false } } },
        { "adid_off", "privacy", "setting", 0, false, false, {
            { HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\AdvertisingInfo", L"Enabled", REG_DWORD, 0, nullptr, false } } },
        // Services: only the start type is changed (never stopped/deleted); the change takes effect after reboot.
        { "svc_diagtrack", "privacy", "setting", 1, true, false, {}, { { L"DiagTrack", SERVICE_DISABLED } } },
        { "svc_sysmain", "performance", "setting", 1, true, false, {}, { { L"SysMain", SERVICE_DISABLED } } },
    };
    return c;
}
const Tweak* FindTweak(const std::string& id) {
    for (const auto& t : Catalog()) if (id == t.id) return &t;
    return nullptr;
}
bool NeedsAdmin(const Tweak& t) {
    if (!t.svcs.empty()) return true;
    for (const auto& o : t.ops) if (o.root == HKEY_LOCAL_MACHINE) return true;
    return false;
}

// ---------- registry primitives ----------
struct Val {
    bool readOk = true;       // false means the value could not be inspected; never treat that as "not set"
    LONG error = ERROR_SUCCESS;
    bool exists = false;
    bool unsupported = false;
    DWORD type = 0;
    DWORD dword = 0;
    std::wstring sz;
};

Val ReadVal(const Op& op) {
    Val v; HKEY h = nullptr;
    LONG r = RegOpenKeyExW(op.root, op.path, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &h);
    if (r == ERROR_FILE_NOT_FOUND) return v; // missing key is a valid "not configured" state
    if (r != ERROR_SUCCESS) { v.readOk = false; v.error = r; return v; }

    DWORD type = 0, size = 0;
    r = RegQueryValueExW(h, op.name, nullptr, &type, nullptr, &size);
    if (r == ERROR_FILE_NOT_FOUND) { RegCloseKey(h); return v; }
    if (r != ERROR_SUCCESS) {
        v.readOk = false; v.error = r; RegCloseKey(h); return v;
    }

    v.exists = true; v.type = type;
    if (type == REG_DWORD) {
        if (size != sizeof(DWORD)) v.unsupported = true;
        else {
            DWORD value = 0, actual = sizeof(value);
            r = RegQueryValueExW(h, op.name, nullptr, nullptr, reinterpret_cast<LPBYTE>(&value), &actual);
            if (r != ERROR_SUCCESS || actual != sizeof(DWORD)) {
                v.readOk = false; v.error = r == ERROR_SUCCESS ? ERROR_INVALID_DATA : r;
            } else v.dword = value;
        }
    } else if (type == REG_SZ) {
        if (size > 4096 || (size % sizeof(wchar_t)) != 0) v.unsupported = true;
        else {
            std::vector<wchar_t> buf(size / sizeof(wchar_t) + 1, L'\0');
            DWORD actual = size;
            if (size != 0) {
                r = RegQueryValueExW(h, op.name, nullptr, nullptr, reinterpret_cast<LPBYTE>(buf.data()), &actual);
                if (r != ERROR_SUCCESS || actual > size || (actual % sizeof(wchar_t)) != 0) {
                    v.readOk = false; v.error = r == ERROR_SUCCESS ? ERROR_INVALID_DATA : r;
                } else {
                    buf.back() = L'\0';
                    const auto end = std::find(buf.begin(), buf.end(), L'\0');
                    v.sz.assign(buf.begin(), end);
                }
            }
        }
    } else {
        v.unsupported = true; // unknown registry type: refuse to overwrite or delete
    }
    RegCloseKey(h);
    return v;
}

bool WriteVal(const Op& op, DWORD type, DWORD dword, const std::wstring& sz) {
    HKEY h = nullptr;
    LONG open = RegCreateKeyExW(op.root, op.path, 0, nullptr, 0,
        KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &h, nullptr);
    if (open != ERROR_SUCCESS) return false;
    LONG r;
    if (type == REG_DWORD) {
        r = RegSetValueExW(h, op.name, 0, REG_DWORD,
            reinterpret_cast<const BYTE*>(&dword), sizeof dword);
    } else if (type == REG_SZ) {
        if (sz.size() > (4096 / sizeof(wchar_t)) - 1) { RegCloseKey(h); return false; }
        r = RegSetValueExW(h, op.name, 0, REG_SZ,
            reinterpret_cast<const BYTE*>(sz.c_str()), static_cast<DWORD>((sz.size() + 1) * sizeof(wchar_t)));
    } else {
        RegCloseKey(h); return false;
    }
    RegCloseKey(h);
    if (r != ERROR_SUCCESS) return false;

    // Read-after-write verification: a successful API return alone is not our commit condition.
    Val check = ReadVal(op);
    if (!check.readOk || !check.exists || check.unsupported || check.type != type) return false;
    return type == REG_DWORD ? check.dword == dword : check.sz == sz;
}

bool DeleteVal(const Op& op) {
    HKEY h = nullptr;
    LONG o = RegOpenKeyExW(op.root, op.path, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &h);
    if (o == ERROR_FILE_NOT_FOUND) return true;
    if (o != ERROR_SUCCESS) return false;
    LONG r = RegDeleteValueW(h, op.name); RegCloseKey(h);
    if (r != ERROR_SUCCESS && r != ERROR_FILE_NOT_FOUND) return false;
    // Confirm deletion; access errors must not be mistaken for successful removal.
    Val check = ReadVal(op);
    return check.readOk && !check.exists;
}
std::wstring DxMerged(const std::wstring& existing) {
    // keep any other DirectX user settings; replace a conflicting SwapEffectUpgradeEnable entry
    std::wstring out, cur; 
    auto flush = [&] { if (!cur.empty() && cur.rfind(L"SwapEffectUpgradeEnable=", 0) != 0) out += cur + L";"; cur.clear(); };
    for (wchar_t ch : existing) { if (ch == L';') flush(); else cur += ch; }
    flush();
    return out + kDxToken;
}
bool Matches(const Op& op, const Val& v) {
    if (!v.readOk || !v.exists || v.unsupported || v.type != op.type) return false;
    if (op.type == REG_DWORD) return v.dword == op.dword;
    if (op.dxMerge) return v.sz.find(op.sz) != std::wstring::npos;
    return v.sz == op.sz;
}
std::string ShowVal(const Val& v) {
    if (!v.readOk) return "(read error: " + std::to_string(v.error) + ")";
    if (!v.exists) return "(not set)";
    if (v.unsupported) return "(unsupported type)";
    return v.type == REG_DWORD ? std::to_string(v.dword) : Narrow(v.sz);
}
std::string OpLabel(const Op& op) {
    const char* r = op.root == HKEY_LOCAL_MACHINE ? "HKLM" : "HKCU";
    return std::string(r) + "\\" + Narrow(op.path) + "\\" + Narrow(op.name);
}

// ---------- service primitives (start type only) ----------
struct SvcVal { bool present = false; DWORD start = 0; bool delayed = false; };

const char* SvcStartName(DWORD s) {
    switch (s) { case SERVICE_BOOT_START: return "boot"; case SERVICE_SYSTEM_START: return "system"; case SERVICE_AUTO_START: return "automatic";
                 case SERVICE_DEMAND_START: return "manual"; case SERVICE_DISABLED: return "disabled"; default: return "unknown"; }
}
SvcVal ReadSvc(const SvcOp& op) {
    SvcVal v; SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT); if (!scm) return v;
    if (SC_HANDLE h = OpenServiceW(scm, op.name, SERVICE_QUERY_CONFIG)) {
        DWORD need = 0; QueryServiceConfigW(h, nullptr, 0, &need);
        if (need) {
            std::vector<BYTE> b(need);
            if (QueryServiceConfigW(h, reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(b.data()), need, &need)) {
                v.present = true; v.start = reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(b.data())->dwStartType;
                SERVICE_DELAYED_AUTO_START_INFO da{}; DWORD n2 = 0;
                if (QueryServiceConfig2W(h, SERVICE_CONFIG_DELAYED_AUTO_START_INFO, reinterpret_cast<LPBYTE>(&da), sizeof da, &n2)) v.delayed = da.fDelayedAutostart != 0;
            }
        }
        CloseServiceHandle(h);
    }
    CloseServiceHandle(scm); return v;
}
bool WriteSvc(const SvcOp& op, DWORD start, bool delayed) {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT); if (!scm) return false;
    bool ok = false;
    if (SC_HANDLE h = OpenServiceW(scm, op.name, SERVICE_CHANGE_CONFIG)) {
        ok = ChangeServiceConfigW(h, SERVICE_NO_CHANGE, start, SERVICE_NO_CHANGE, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr) != 0;
        if (ok && start == SERVICE_AUTO_START) {      // the delayed flag is only valid for automatic services
            SERVICE_DELAYED_AUTO_START_INFO da{ delayed ? TRUE : FALSE };
            ok = ChangeServiceConfig2W(h, SERVICE_CONFIG_DELAYED_AUTO_START_INFO, &da) != 0;
        }
        CloseServiceHandle(h);
    }
    CloseServiceHandle(scm); return ok;
}
// Number of RUNNING services that depend on this one (disabling it could break them).
size_t SvcActiveDependents(const SvcOp& op) {
    size_t n = 0; SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT); if (!scm) return 0;
    if (SC_HANDLE h = OpenServiceW(scm, op.name, SERVICE_ENUMERATE_DEPENDENTS)) {
        DWORD bytes = 0, cnt = 0;
        if (!EnumDependentServicesW(h, SERVICE_ACTIVE, nullptr, 0, &bytes, &cnt) && GetLastError() == ERROR_MORE_DATA) n = cnt ? cnt : 1;
        CloseServiceHandle(h);
    }
    CloseServiceHandle(scm); return n;
}

// ---------- power plan primitives ----------
bool GetActiveScheme(GUID& g) {
    GUID* p = nullptr;
    if (PowerGetActiveScheme(nullptr, &p) != ERROR_SUCCESS || !p) return false;
    g = *p; LocalFree(p); return true;
}
bool SchemeExists(const GUID& want) {
    for (ULONG i = 0; i < 64; ++i) {
        GUID g{}; DWORD sz = sizeof g;
        DWORD r = PowerEnumerate(nullptr, nullptr, nullptr, ACCESS_SCHEME, i, reinterpret_cast<UCHAR*>(&g), &sz);
        if (r != ERROR_SUCCESS) break;
        if (IsEqualGUID(g, want)) return true;
    }
    return false;
}
std::string GuidStr(const GUID& g) { wchar_t b[64]{}; StringFromGUID2(g, b, 64); return Narrow(b); }
bool ParseGuid(const std::string& s, GUID& g) { return CLSIDFromString(Widen(s).c_str(), &g) == S_OK; }
std::string SchemeName(const GUID& g) {
    wchar_t buf[256]{}; DWORD sz = sizeof buf;
    if (PowerReadFriendlyName(nullptr, &g, nullptr, nullptr, reinterpret_cast<PUCHAR>(buf), &sz) == ERROR_SUCCESS && buf[0]) return Narrow(buf);
    return GuidStr(g);
}

// ---------- transaction store ----------
std::mutex g_mx;
std::unique_ptr<TxStore> g_store;   // durable store: checksum + .bak + never overwrites a damaged file
std::string g_histNote;             // non-empty when history had to be recovered / was unreadable (shown in the UI list)
unsigned g_counter = 0;

std::wstring HistPath() { return DataDir() + L"\\history.json"; }
void LoadHist() {
    if (g_store) return;
    g_store = std::make_unique<TxStore>(std::filesystem::path(HistPath()));
    switch (g_store->load()) {
        case TxStore::LoadResult::RecoveredFromBackup:
            g_histNote = "HISTORY_RECOVERED_FROM_BACKUP"; Log("history_recovered_from_backup", g_store->lastError); break;
        case TxStore::LoadResult::Corrupt:
            // Pending transactions (if any) could not be read: say so loudly instead of silently starting empty.
            g_histNote = "HISTORY_CORRUPT"; Log("history_corrupt", g_store->lastError); break;
        default: break;
    }
}
bool SaveHist() { return g_store->save(); }
bool SetStatus(const std::string& txid, const char* status) {
    return g_store && g_store->setField(txid, "status", Json(status));
}
const Json* FindLatest(const std::string& tweak, const char* status) {
    int i = g_store->findLatest(tweak, status);
    return i < 0 ? nullptr : &g_store->at(static_cast<size_t>(i));
}

bool Restore(const Tweak& t, const Json& tx) {
    bool ok = true;
    const Json* ops = tx.find("ops");
    // Snapshot must cover every op of the catalog entry; otherwise part of the change cannot be undone.
    if (!t.ops.empty() && !(ops && ops->isArray() && ops->size() == t.ops.size())) ok = false;
    if (ops && ops->isArray()) {
        for (size_t i = 0; i < ops->size() && i < t.ops.size(); ++i) {
            const Json& s = ops->at(i); const Op& op = t.ops[i];
            if (s.getBool("existed")) {
                bool w = op.type == REG_DWORD
                    ? WriteVal(op, REG_DWORD, static_cast<DWORD>(s.getNumber("dword")), L"")
                    : WriteVal(op, REG_SZ, 0, Widen(s.getString("sz")));
                if (!w) ok = false;
            } else if (!DeleteVal(op)) ok = false;
        }
    }
    const Json* svs = tx.find("svcs");
    if (!t.svcs.empty() && !(svs && svs->isArray() && svs->size() == t.svcs.size())) ok = false;
    if (svs && svs->isArray()) {
        for (size_t i = 0; i < svs->size() && i < t.svcs.size(); ++i) {
            const Json& s = svs->at(i);
            if (!s.getBool("existed")) continue;     // service did not exist at snapshot time: nothing to put back
            if (!WriteSvc(t.svcs[i], static_cast<DWORD>(s.getNumber("start")), s.getBool("delayed"))) ok = false;
        }
    }
    if (t.power) {
        GUID prev{};
        const Json* p = tx.find("powerPrev");
        if (p && p->isString() && ParseGuid(p->asString(), prev)) { if (PowerSetActiveScheme(nullptr, &prev) != ERROR_SUCCESS) ok = false; }
    }
    return ok;
}

bool IsApplied(const Tweak& t) {
    if (t.power) { GUID g{}; return GetActiveScheme(g) && IsEqualGUID(g, kHighPerf); }
    for (const auto& o : t.ops) if (!Matches(o, ReadVal(o))) return false;
    for (const auto& sv : t.svcs) { SvcVal v = ReadSvc(sv); if (!v.present || v.start != sv.target) return false; }
    return true;
}
bool Available(const Tweak& t, std::string& why) {
    if (t.power && !SchemeExists(kHighPerf)) { why = "unsupported"; return false; }
    if (const TweakMeta* m = FindMeta(t.id)) { std::string r; if (!TweakSupported(*m, GetBuildInfo(), r)) { why = "unsupported"; return false; } }
    for (const auto& sv : t.svcs) if (!ReadSvc(sv).present) { why = "unsupported"; return false; }
    if (NeedsAdmin(t) && !IsElevated()) { why = "needs_admin"; return false; }
    return true;
}
std::string NewTxId() { return "tx" + std::to_string(static_cast<long long>(std::time(nullptr))) + "-" + std::to_string(GetTickCount64() % 100000) + "-" + std::to_string(++g_counter); }

} // namespace

// ================= public API =================
Json Tweaks_List() {
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    Json out = Json::object(); Json arr = Json::array();
    for (const auto& t : Catalog()) {
        Json o = Json::object(); std::string why;
        o.set("id", t.id); o.set("category", t.category); o.set("kind", t.kind);
        o.set("risk", t.risk); o.set("reboot", t.reboot); o.set("admin", NeedsAdmin(t));
        o.set("applied", IsApplied(t));
        o.set("revertable", FindLatest(t.id, "applied") != nullptr);
        o.set("pending", FindLatest(t.id, "pending") != nullptr);
        bool av = Available(t, why);
        o.set("available", av); o.set("reason", av ? "" : why);
        if (const TweakMeta* m = FindMeta(t.id)) {
            o.set("documented", m->documented); o.set("source", m->source); o.set("minBuild", static_cast<unsigned>(m->minBuild));
        }
        arr.push(o);
    }
    out.set("tweaks", arr); out.set("elevated", IsElevated()); out.set("historyNote", g_histNote);
    return out;
}

Json Tweaks_Preview(const std::string& id, std::string& err) {
    const Tweak* t = FindTweak(id); if (!t) { err = "UNKNOWN_TWEAK"; return Json(); }
    Json arr = Json::array();
    if (t->power) {
        GUID g{}; Json o = Json::object();
        o.set("target", "Active power plan"); o.set("current", GetActiveScheme(g) ? SchemeName(g) : "(unknown)"); o.set("next", SchemeName(kHighPerf));
        arr.push(o);
    }
    for (const auto& op : t->ops) {
        Val v = ReadVal(op); Json o = Json::object();
        o.set("target", OpLabel(op)); o.set("current", ShowVal(v));
        o.set("next", op.type == REG_DWORD ? std::to_string(op.dword) : Narrow(op.dxMerge ? DxMerged(v.sz) : std::wstring(op.sz)));
        arr.push(o);
    }
    for (const auto& sv : t->svcs) {
        SvcVal v = ReadSvc(sv); Json o = Json::object();
        o.set("target", "Service " + Narrow(sv.name) + " start type"); o.set("current", v.present ? SvcStartName(v.start) : "(not installed)");
        o.set("next", SvcStartName(sv.target));
        o.set("activeDependents", static_cast<unsigned long long>(SvcActiveDependents(sv)));
        arr.push(o);
    }
    Json res = Json::object(); res.set("id", id); res.set("changes", arr); return res;
}

Json Tweaks_Apply(const std::string& id, std::string& err) {
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    const Tweak* t = FindTweak(id); if (!t) { err = "UNKNOWN_TWEAK"; return Json(); }
    std::string why;
    if (!Available(*t, why)) { err = why == "needs_admin" ? "ADMIN_REQUIRED" : "UNSUPPORTED"; return Json(); }
    if (FindLatest(id, "pending")) { err = "ROLLBACK_PENDING"; return Json(); }
    if (IsApplied(*t)) { err = "ALREADY_APPLIED"; return Json(); }

    // dependency guard: never change a service while running services depend on it
    for (const auto& sv : t->svcs) if (SvcActiveDependents(sv) > 0) { err = "SERVICE_HAS_ACTIVE_DEPENDENTS"; return Json(); }

    // 1) snapshot
    Json tx = Json::object(); Json ops = Json::array(); std::vector<Val> before;
    for (const auto& op : t->ops) {
        Val v = ReadVal(op);
        if (!v.readOk) { err = "REGISTRY_READ_FAILED"; return Json(); }
        if (v.unsupported || (v.exists && v.type != op.type)) { err = "UNEXPECTED_EXISTING_VALUE"; return Json(); }
        before.push_back(v);
        Json s = Json::object(); s.set("existed", v.exists);
        if (v.exists) { if (op.type == REG_DWORD) s.set("dword", static_cast<unsigned>(v.dword)); else s.set("sz", Narrow(v.sz)); }
        ops.push(s);
    }
    Json svs = Json::array();
    for (const auto& sv : t->svcs) {
        SvcVal v = ReadSvc(sv); Json s = Json::object(); s.set("existed", v.present);
        if (v.present) { s.set("start", static_cast<unsigned>(v.start)); s.set("delayed", v.delayed); }
        svs.push(s);
    }
    tx.set("svcs", svs);
    tx.set("tx", NewTxId()); tx.set("tweak", id); tx.set("time", static_cast<long long>(std::time(nullptr)));
    tx.set("status", "pending"); tx.set("ops", ops);
    if (t->power) { GUID g{}; if (!GetActiveScheme(g)) { err = "SNAPSHOT_FAILED"; return Json(); } tx.set("powerPrev", GuidStr(g)); }
    const std::string txid = tx.getString("tx");
    g_store->push(tx);
    if (!SaveHist()) { g_store->popLast(); err = "HISTORY_WRITE_FAILED"; return Json(); }  // write-ahead must succeed

    // 2) apply
    bool ok = true;
    for (size_t i = 0; i < t->ops.size() && ok; ++i) {
        const Op& op = t->ops[i];
        ok = op.type == REG_DWORD ? WriteVal(op, REG_DWORD, op.dword, L"")
                                  : WriteVal(op, REG_SZ, 0, op.dxMerge ? DxMerged(before[i].sz) : std::wstring(op.sz));
    }
    for (size_t i = 0; i < t->svcs.size() && ok; ++i) ok = WriteSvc(t->svcs[i], t->svcs[i].target, false);
    if (ok && t->power) ok = PowerSetActiveScheme(nullptr, &kHighPerf) == ERROR_SUCCESS;

    // 3) verify (read back)
    if (ok) ok = IsApplied(*t);

    if (!ok) {
        if (Restore(*t, tx)) {
            if (!SetStatus(txid, "failed") || !SaveHist())
                Log("history_write_failed", "after rollback of " + txid);   // disk still says pending: recovery safely retries
            Log("apply_failed_rolled_back", id); err = "APPLY_FAILED"; return Json();
        }
        // Rollback itself failed: some values may still be changed. Keep the transaction "pending"
        // (with its snapshot) so recovery retries it on next launch / via Retry; never claim "failed" here.
        g_store->setField(txid, "error", Json("ROLLBACK_FAILED"));
        if (!SaveHist()) Log("history_write_failed", "after failed rollback of " + txid);
        Log("apply_failed_rollback_failed", id); err = "ROLLBACK_FAILED"; return Json();
    }
    // Commit the applied state only after the registry changes have been verified.
    // If this final write fails, immediately restore the snapshot. The durable on-disk
    // record remains "pending", so startup recovery can safely retry if needed.
    if (!SetStatus(txid, "applied") || !SaveHist()) {
        if (Restore(*t, tx)) {
            SetStatus(txid, "failed");
            if (!SaveHist()) Log("history_write_failed", "after apply commit rollback of " + txid);
            Log("apply_commit_failed_rolled_back", id);
            err = "HISTORY_WRITE_FAILED";
            return Json();
        }
        g_store->setField(txid, "error", Json("ROLLBACK_FAILED_AFTER_HISTORY_WRITE_FAILURE"));
        if (!SaveHist()) Log("history_write_failed", "after failed apply commit rollback of " + txid);
        Log("apply_commit_failed_rollback_failed", id);
        err = "ROLLBACK_FAILED";
        return Json();
    }
    Log("applied", id);
    Json res = Json::object(); res.set("id", id); res.set("tx", txid); res.set("reboot", t->reboot); return res;
}

Json Tweaks_Revert(const std::string& id, std::string& err) {
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    const Tweak* t = FindTweak(id); if (!t) { err = "UNKNOWN_TWEAK"; return Json(); }
    const Json* tx = FindLatest(id, "applied");
    if (!tx) { err = "NOTHING_TO_REVERT"; return Json(); }
    if (NeedsAdmin(*t) && !IsElevated()) { err = "ADMIN_REQUIRED"; return Json(); }
    Json copy = *tx; const std::string txid = copy.getString("tx");

    // Write-ahead marker: if the process exits during restoration, recovery will
    // retry the snapshot restore instead of believing the tweak is still applied.
    if (!SetStatus(txid, "pending") || !SaveHist()) {
        SetStatus(txid, "applied");
        err = "HISTORY_WRITE_FAILED";
        return Json();
    }

    if (!Restore(*t, copy)) {
        g_store->setField(txid, "error", Json("RESTORE_FAILED"));
        if (!SaveHist()) Log("history_write_failed", "after failed revert of " + txid);
        Log("revert_failed", id);
        err = "REVERT_FAILED";
        return Json(); // leave pending: recovery must retry; never claim the state is known
    }

    if (!SetStatus(txid, "reverted") || !SaveHist()) {
        Log("history_write_failed", "after revert of " + txid);
        err = "HISTORY_WRITE_FAILED"; // durable record remains pending; recovery can safely retry
        return Json();
    }
    Log("reverted", id);
    Json res = Json::object(); res.set("id", id); res.set("reboot", t->reboot); return res;
}

Json Tweaks_RevertAll() {
    int ok = 0, fail = 0;
    for (const auto& t : Catalog()) {
        bool has; { std::lock_guard<std::mutex> lk(g_mx); LoadHist(); has = FindLatest(t.id, "applied") != nullptr; }
        if (!has) continue;
        std::string err; Tweaks_Revert(t.id, err);
        if (err.empty()) ++ok; else ++fail;
    }
    Json r = Json::object(); r.set("reverted", ok); r.set("failed", fail); return r;
}

Json Tweaks_History() {
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    Json arr = Json::array();
    for (size_t i = g_store->size(), n = 0; i-- > 0 && n < 50; ++n) {
        const Json& t = g_store->at(i); Json o = Json::object();
        o.set("tx", t.getString("tx")); o.set("tweak", t.getString("tweak"));
        o.set("time", t.getNumber("time")); o.set("status", t.getString("status"));
        arr.push(o);
    }
    Json r = Json::object(); r.set("history", arr); return r;
}

Json Tweaks_ExportBackup(std::string& err) {
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    Json txs = Json::array();
    for (size_t i = 0; i < g_store->size(); ++i) txs.push(g_store->at(i));
    Json doc = Json::object();
    doc.set("format", "black_core_backup"); doc.set("version", 1);
    doc.set("created", static_cast<long long>(std::time(nullptr)));
    doc.set("checksum", TxStore::checksum(txs.dump()));     // same FNV-1a as the history file: detects truncation/edits
    Json st = Json::array();
    for (const auto& t : Catalog()) { Json o = Json::object(); o.set("id", t.id); o.set("applied", IsApplied(t)); st.push(o); }
    doc.set("states", st); doc.set("txs", txs);
    const std::wstring dir = SubDir(L"exports");            // separate from the launcher's "backups" folder (program files)
    const std::wstring file = dir + L"\\history-export-" + std::to_wstring(static_cast<long long>(std::time(nullptr))) + L".json";
    if (!WriteFileAtomic(file, doc.dump())) { Log("export_failed", Narrow(file)); err = "EXPORT_FAILED"; return Json(); }
    Log("exported", Narrow(file));
    Json r = Json::object(); r.set("file", Narrow(file)); r.set("count", static_cast<unsigned long long>(txs.size())); return r;
}

int Tweaks_RecoverPending() {
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    bool changed = false; int unresolved = 0;
    for (const auto& txid : g_store->withStatus("pending")) {
        int idx = g_store->indexOf(txid); if (idx < 0) continue;
        Json tx = g_store->at(static_cast<size_t>(idx));          // copy: store is mutated below
        const Tweak* t = FindTweak(tx.getString("tweak"));
        const char* why = nullptr;
        if (!t) why = "UNKNOWN_TWEAK";                            // tweak removed/renamed in this build: cannot undo automatically
        else if (!Restore(*t, tx)) why = "RESTORE_FAILED";        // e.g. needs admin
        if (!why) {
            if (!SetStatus(txid, "rolledback")) { ++unresolved; continue; }
            g_store->setField(txid, "error", Json("")); Log("recovered", txid); changed = true;
        } else {
            // stays pending (never hide a possibly half-applied change); record why + how often we tried
            g_store->setField(txid, "error", Json(why));
            g_store->setField(txid, "attempts", Json(static_cast<int>(tx.getNumber("attempts")) + 1));
            Log("recover_failed", txid + " " + why); ++unresolved; changed = true;
        }
    }
    if (changed && !SaveHist()) Log("history_write_failed", "after recovery");
    return unresolved;
}


// ================= catalog / policy / recovery / backup import =================
namespace {
// caller holds g_mx
std::vector<CurrentState> CurrentStates() {
    LoadHist(); std::vector<CurrentState> v;
    for (const auto& t : Catalog()) v.push_back({ t.id, IsApplied(t), FindLatest(t.id, "applied") != nullptr });
    return v;
}
bool ReadExport(const std::string& name, std::string& text, std::string& err) {
    if (!ValidExportName(name)) { err = "BAD_NAME"; return false; }
    const std::wstring path = SubDir(L"exports") + L"\\" + Widen(name);
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) { err = "BACKUP_NOT_FOUND"; return false; }
    if (fa.nFileSizeHigh != 0 || fa.nFileSizeLow > (16u << 20)) { err = "BACKUP_TOO_LARGE"; return false; }
    if (!ReadFileText(path, text)) { err = "BACKUP_READ_FAILED"; return false; }
    return true;
}
Json PlanToJson(const std::vector<PlanItem>& plan) {
    Json arr = Json::array();
    for (const auto& p : plan) { Json o = Json::object(); o.set("id", p.id); o.set("action", p.action); arr.push(o); }
    return arr;
}
const char* TypeName(DWORD t) { return t == REG_DWORD ? "REG_DWORD" : "REG_SZ"; }
} // namespace

Json Tweaks_Catalog() {
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    Json out = Json::object(), arr = Json::array(); const BuildInfo bi = GetBuildInfo();
    for (const auto& t : Catalog()) {
        Json o = Json::object(); o.set("id", t.id); o.set("category", t.category); o.set("kind", t.kind);
        o.set("risk", t.risk); o.set("reboot", t.reboot); o.set("admin", NeedsAdmin(t));
        if (const TweakMeta* m = FindMeta(t.id)) {
            std::string why; o.set("supported", TweakSupported(*m, bi, why)); o.set("unsupportedReason", why);
            o.set("minBuild", static_cast<unsigned>(m->minBuild)); o.set("windowsDefault", m->windowsDefault);
            o.set("documented", m->documented); o.set("source", m->source); o.set("note", m->note);
            o.set("admxFile", m->admxFile); o.set("admxPolicy", m->admxPolicy);
            o.set("recommended", RecommendationJson(*m, t.risk, t.reboot));
        }
        Json ops = Json::array();
        for (const auto& op : t.ops) {
            Json x = Json::object(); x.set("path", OpLabel(op)); x.set("type", TypeName(op.type));
            x.set("target", op.type == REG_DWORD ? std::to_string(op.dword) : Narrow(op.sz));
            x.set("merge", op.dxMerge); x.set("current", ShowVal(ReadVal(op))); ops.push(x);
        }
        o.set("registry", ops);
        Json svs = Json::array();
        for (const auto& sv : t.svcs) { SvcVal v = ReadSvc(sv); Json x = Json::object(); x.set("name", Narrow(sv.name)); x.set("current", v.present ? SvcStartName(v.start) : "(not installed)"); x.set("target", SvcStartName(sv.target)); svs.push(x); }
        o.set("services", svs); o.set("power", t.power);
        arr.push(o);
    }
    out.set("entries", arr); out.set("count", static_cast<unsigned>(arr.size()));
    return out;
}

Json Tweaks_PolicyCatalog() {
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    const BuildInfo bi = GetBuildInfo();
    Json out = Json::object(), arr = Json::array();
    out.set("gpedit", EditionHasGpedit(bi.edition)); out.set("edition", bi.edition);
    for (const auto& t : Catalog()) {
        if (std::string(t.kind) != "policy") continue;
        const TweakMeta* m = FindMeta(t.id); if (!m) continue;
        Json o = Json::object(); o.set("id", t.id); o.set("admxFile", m->admxFile); o.set("admxPolicy", m->admxPolicy);
        o.set("documented", m->documented); o.set("source", m->source); o.set("note", m->note);
        o.set("windowsDefault", m->windowsDefault); o.set("recommended", RecommendationJson(*m, t.risk, t.reboot));
        std::string why; o.set("supported", TweakSupported(*m, bi, why));
        Json ops = Json::array(); bool anyExists = false, allMatch = !t.ops.empty(), readError = false;
        for (const auto& op : t.ops) {
            Val v = ReadVal(op); readError = readError || !v.readOk;
            anyExists = anyExists || v.exists; allMatch = allMatch && Matches(op, v);
            Json x = Json::object(); x.set("path", OpLabel(op)); x.set("current", ShowVal(v));
            x.set("target", op.type == REG_DWORD ? std::to_string(op.dword) : Narrow(op.sz)); ops.push(x);
        }
        const bool ours = FindLatest(t.id, "applied") != nullptr;
        // who owns the value? A value we did not write (domain GPO, MDM, another tool) must not be silently overridden.
        const char* state = readError ? "read_error" : (!anyExists ? "not_configured" : (allMatch ? (ours ? "applied_by_app" : "set_externally_same_value") : "set_externally_different_value"));
        o.set("state", state); o.set("conflict", !readError && anyExists && !allMatch && !ours);
        o.set("registry", ops);
        if (!EditionHasGpedit(bi.edition)) o.set("policyNote", "NO_GPEDIT_ON_THIS_EDITION");
        arr.push(o);
    }
    out.set("policies", arr); return out;
}

std::vector<std::string> Tweaks_AppliedIds() {
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    std::vector<std::string> ids; for (const auto& t : Catalog()) if (IsApplied(t)) ids.push_back(t.id);
    return ids;
}

Json Tweaks_RecoveryStatus() {
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    Json out = Json::object(), arr = Json::array();
    for (const auto& txid : g_store->withStatus("pending")) {
        int i = g_store->indexOf(txid); if (i < 0) continue;
        const Json& t = g_store->at(static_cast<size_t>(i)); Json o = Json::object();
        o.set("tx", txid); o.set("tweak", t.getString("tweak")); o.set("time", t.getNumber("time"));
        o.set("error", t.getString("error")); o.set("attempts", static_cast<int>(t.getNumber("attempts")));
        arr.push(o);
    }
    out.set("pending", arr); out.set("unresolved", static_cast<unsigned>(arr.size())); out.set("historyNote", g_histNote);
    out.set("canRetry", !arr.size() ? false : true); out.set("elevated", IsElevated());
    return out;
}

Json Backup_List() {
    Json out = Json::object(), arr = Json::array(); std::vector<std::string> names;
    const std::wstring dir = SubDir(L"exports");
    WIN32_FIND_DATAW fd{}; HANDLE h = FindFirstFileW((dir + L"\\history-export-*.json").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) { std::string n = Narrow(fd.cFileName); if (ValidExportName(n)) names.push_back(n); } } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) { return a.size() != b.size() ? a.size() > b.size() : a > b; });   // newest first
    if (names.size() > 30) names.resize(30);
    for (const auto& n : names) {
        Json o = Json::object(); o.set("name", n); std::string text, err; BackupDoc d;
        if (ReadExport(n, text, err) && ValidateBackup(text, d, err)) { o.set("valid", true); o.set("created", d.created); o.set("transactions", static_cast<unsigned long long>(d.txCount)); o.set("tweaks", static_cast<unsigned long long>(d.states.size())); }
        else { o.set("valid", false); o.set("error", err); }
        arr.push(o);
    }
    out.set("backups", arr); return out;
}

Json Backup_Inspect(const std::string& name, std::string& err) {
    std::string text; BackupDoc d;
    if (!ReadExport(name, text, err) || !ValidateBackup(text, d, err)) return Json();
    std::vector<PlanItem> plan; { std::lock_guard<std::mutex> lk(g_mx); plan = PlanRestore(d, CurrentStates()); }
    Json out = Json::object(); out.set("name", name); out.set("created", d.created); out.set("transactions", static_cast<unsigned long long>(d.txCount));
    out.set("plan", PlanToJson(plan)); return out;
}

Json Backup_Restore(const std::string& name, std::string& err) {
    std::string text; BackupDoc d;
    if (!ReadExport(name, text, err) || !ValidateBackup(text, d, err)) return Json();
    std::vector<PlanItem> plan; bool pending = false;
    { std::lock_guard<std::mutex> lk(g_mx); plan = PlanRestore(d, CurrentStates()); pending = !g_store->withStatus("pending").empty(); }
    if (pending) { err = "ROLLBACK_PENDING"; return Json(); }            // never stack changes on top of an unresolved transaction
    bool any = false; for (const auto& p : plan) if (p.action == "apply" || p.action == "revert") any = true;
    Json out = Json::object(), results = Json::array();
    if (any) {
        std::string e2; Json safety = Tweaks_ExportBackup(e2);              // restore point of the CURRENT state first
        if (!e2.empty()) { err = "SAFETY_EXPORT_FAILED"; return Json(); }
        out.set("safetyBackup", safety.getString("file"));
    }
    int ok = 0, failed = 0;
    for (const auto& p : plan) {
        Json r = Json::object(); r.set("id", p.id); r.set("action", p.action);
        if (p.action == "apply" || p.action == "revert") {
            std::string e;
            if (p.action == "apply") Tweaks_Apply(p.id, e); else Tweaks_Revert(p.id, e);
            r.set("result", e.empty() ? "ok" : e); if (e.empty()) ++ok; else ++failed;
        } else r.set("result", "skipped");
        results.push(r);
    }
    out.set("results", results); out.set("ok", ok); out.set("failed", failed); Log("backup_restored", name);
    return out;
}

} // namespace bc
