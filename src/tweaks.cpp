// Transactional tweak engine.
// Flow for every change: Detect -> Snapshot (write-ahead, atomic) -> Apply -> Verify -> Log -> Revert-able.
// The ONLY things this file can modify are the registry values / power plan listed in the static catalog below.
// No string coming from JavaScript is ever used as a registry path, value name or command line.
#include "tweaks.hpp"
#include "txstore.hpp"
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
struct Tweak {
    const char* id; const char* category; const char* kind;   // kind: "setting" | "policy"
    int risk;                                                  // 0 safe, 1 moderate, 2 risky
    bool reboot; bool power;
    std::vector<Op> ops;
};

constexpr const wchar_t* kDxToken = L"SwapEffectUpgradeEnable=1;";
const GUID kHighPerf = { 0x8c5e7fda, 0xe8bf, 0x4a96, { 0x9a, 0x85, 0xa6, 0xe2, 0x3a, 0x8c, 0x63, 0x5c } };

const std::vector<Tweak>& Catalog() {
    static const std::vector<Tweak> c = {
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
    };
    return c;
}
const Tweak* FindTweak(const std::string& id) {
    for (const auto& t : Catalog()) if (id == t.id) return &t;
    return nullptr;
}
bool NeedsAdmin(const Tweak& t) {
    for (const auto& o : t.ops) if (o.root == HKEY_LOCAL_MACHINE) return true;
    return false;
}

// ---------- registry primitives ----------
struct Val { bool exists = false; bool unsupported = false; DWORD type = 0; DWORD dword = 0; std::wstring sz; };

Val ReadVal(const Op& op) {
    Val v; HKEY h = nullptr;
    if (RegOpenKeyExW(op.root, op.path, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &h) != ERROR_SUCCESS) return v;
    DWORD type = 0, size = 0;
    if (RegQueryValueExW(h, op.name, nullptr, &type, nullptr, &size) == ERROR_SUCCESS) {
        v.exists = true; v.type = type;
        if (type == REG_DWORD && size == sizeof(DWORD)) {
            RegQueryValueExW(h, op.name, nullptr, nullptr, reinterpret_cast<LPBYTE>(&v.dword), &size);
        } else if (type == REG_SZ && size <= 4096) {
            std::vector<wchar_t> buf(size / sizeof(wchar_t) + 2, L'\0');
            DWORD sz2 = size;
            if (RegQueryValueExW(h, op.name, nullptr, nullptr, reinterpret_cast<LPBYTE>(buf.data()), &sz2) == ERROR_SUCCESS) v.sz = buf.data();
        } else v.unsupported = true;   // unknown type/size: refuse to touch
    }
    RegCloseKey(h); return v;
}
bool WriteVal(const Op& op, DWORD type, DWORD dword, const std::wstring& sz) {
    HKEY h = nullptr;
    if (RegCreateKeyExW(op.root, op.path, 0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &h, nullptr) != ERROR_SUCCESS) return false;
    LONG r;
    if (type == REG_DWORD) r = RegSetValueExW(h, op.name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&dword), sizeof dword);
    else r = RegSetValueExW(h, op.name, 0, REG_SZ, reinterpret_cast<const BYTE*>(sz.c_str()), static_cast<DWORD>((sz.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(h); return r == ERROR_SUCCESS;
}
bool DeleteVal(const Op& op) {
    HKEY h = nullptr;
    LONG o = RegOpenKeyExW(op.root, op.path, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &h);
    if (o == ERROR_FILE_NOT_FOUND) return true;
    if (o != ERROR_SUCCESS) return false;
    LONG r = RegDeleteValueW(h, op.name); RegCloseKey(h);
    return r == ERROR_SUCCESS || r == ERROR_FILE_NOT_FOUND;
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
    if (!v.exists || v.unsupported || v.type != op.type) return false;
    if (op.type == REG_DWORD) return v.dword == op.dword;
    if (op.dxMerge) return v.sz.find(op.sz) != std::wstring::npos;
    return v.sz == op.sz;
}
std::string ShowVal(const Val& v) {
    if (!v.exists) return "(not set)";
    if (v.unsupported) return "(unsupported type)";
    return v.type == REG_DWORD ? std::to_string(v.dword) : Narrow(v.sz);
}
std::string OpLabel(const Op& op) {
    const char* r = op.root == HKEY_LOCAL_MACHINE ? "HKLM" : "HKCU";
    return std::string(r) + "\\" + Narrow(op.path) + "\\" + Narrow(op.name);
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
void SetStatus(const std::string& txid, const char* status) { g_store->setField(txid, "status", Json(status)); }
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
    return true;
}
bool Available(const Tweak& t, std::string& why) {
    if (t.power && !SchemeExists(kHighPerf)) { why = "unsupported"; return false; }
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
    Json res = Json::object(); res.set("id", id); res.set("changes", arr); return res;
}

Json Tweaks_Apply(const std::string& id, std::string& err) {
    std::lock_guard<std::mutex> lk(g_mx); LoadHist();
    const Tweak* t = FindTweak(id); if (!t) { err = "UNKNOWN_TWEAK"; return Json(); }
    std::string why;
    if (!Available(*t, why)) { err = why == "needs_admin" ? "ADMIN_REQUIRED" : "UNSUPPORTED"; return Json(); }
    if (FindLatest(id, "pending")) { err = "ROLLBACK_PENDING"; return Json(); }
    if (IsApplied(*t)) { err = "ALREADY_APPLIED"; return Json(); }

    // 1) snapshot
    Json tx = Json::object(); Json ops = Json::array(); std::vector<Val> before;
    for (const auto& op : t->ops) {
        Val v = ReadVal(op);
        if (v.unsupported || (v.exists && v.type != op.type)) { err = "UNEXPECTED_EXISTING_VALUE"; return Json(); }
        before.push_back(v);
        Json s = Json::object(); s.set("existed", v.exists);
        if (v.exists) { if (op.type == REG_DWORD) s.set("dword", static_cast<unsigned>(v.dword)); else s.set("sz", Narrow(v.sz)); }
        ops.push(s);
    }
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
    if (ok && t->power) ok = PowerSetActiveScheme(nullptr, &kHighPerf) == ERROR_SUCCESS;

    // 3) verify (read back)
    if (ok) ok = IsApplied(*t);

    if (!ok) {
        if (Restore(*t, tx)) {
            SetStatus(txid, "failed");
            if (!SaveHist()) Log("history_write_failed", "after rollback of " + txid);   // disk still says pending: safe, recovery will re-verify
            Log("apply_failed_rolled_back", id); err = "APPLY_FAILED"; return Json();
        }
        // Rollback itself failed: some values may still be changed. Keep the transaction "pending"
        // (with its snapshot) so recovery retries it on next launch / via Retry; never claim "failed" here.
        g_store->setField(txid, "error", Json("ROLLBACK_FAILED"));
        if (!SaveHist()) Log("history_write_failed", "after failed rollback of " + txid);
        Log("apply_failed_rollback_failed", id); err = "ROLLBACK_FAILED"; return Json();
    }
    SetStatus(txid, "applied"); SaveHist();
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
    if (!Restore(*t, copy)) { Log("revert_failed", id); err = "REVERT_FAILED"; return Json(); }
    SetStatus(txid, "reverted"); SaveHist(); Log("reverted", id);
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
            SetStatus(txid, "rolledback"); g_store->setField(txid, "error", Json("")); Log("recovered", txid); changed = true;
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

} // namespace bc
