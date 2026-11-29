// Update installer (Phase 2). See installer.hpp.
// Safety model:
//   * only the zip that passed SHA-256 in this session is installed, and it is re-hashed right before use (no TOCTOU)
//   * the zip is extracted into a staging folder and the EXTRACTED tree must match an allowlist (no reparse points, no stray files)
//   * a journal is written BEFORE any file is touched; an interrupted install is rolled back on the next start
//   * files are never overwritten in place: the old file is renamed to <name>.bcold first, so rollback is a rename
#include "installer.hpp"
#include "../src/util.hpp"
#include "../src/config.hpp"
#include "../src/sha256.hpp"
#include "../src/updatelogic.hpp"
#include <tlhelp32.h>
#include <shellapi.h>
#include <vector>
#include <algorithm>

namespace bc {
namespace {

std::wstring AppDir() { wchar_t p[MAX_PATH]{}; GetModuleFileNameW(nullptr, p, MAX_PATH); std::wstring d(p); return d.substr(0, d.find_last_of(L"\\/")); }
std::wstring JournalPath() { return DataDir() + L"\\install_journal.json"; }
std::wstring W(const std::string& rel) { std::wstring w = Widen(rel); for (auto& c : w) if (c == L'/') c = L'\\'; return w; }
bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
bool IsReparse(DWORD attr) { return (attr & FILE_ATTRIBUTE_REPARSE_POINT) != 0; }

void EnsureParent(const std::wstring& file) {
    for (size_t i = 0; i < file.size(); ++i)
        if (file[i] == L'\\' && i > 2) CreateDirectoryW(file.substr(0, i).c_str(), nullptr);   // creates each missing level; existing ones just fail harmlessly
}

// Recursive delete that never follows reparse points.
void RemoveTree(const std::wstring& dir) {
    WIN32_FIND_DATAW fd{}; HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            const std::wstring n = fd.cFileName; if (n == L"." || n == L"..") continue;
            const std::wstring full = dir + L"\\" + n;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (IsReparse(fd.dwFileAttributes)) RemoveDirectoryW(full.c_str()); else RemoveTree(full);
            } else { SetFileAttributesW(full.c_str(), FILE_ATTRIBUTE_NORMAL); DeleteFileW(full.c_str()); }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir.c_str());
}

// Lists files below root as "a/b.js". badReason is set when something is not allowed (reparse point, unexpected name, ...).
void ListTree(const std::wstring& root, const std::string& relBase, std::vector<std::string>& files, std::string& badReason, bool strict) {
    WIN32_FIND_DATAW fd{}; HANDLE h = FindFirstFileW((root + (relBase.empty() ? L"" : L"\\" + W(relBase)) + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring wn = fd.cFileName; if (wn == L"." || wn == L"..") continue;
        const std::string rel = relBase.empty() ? Narrow(wn) : relBase + "/" + Narrow(wn);
        if (IsReparse(fd.dwFileAttributes)) { badReason = "reparse:" + rel; continue; }
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (strict && !IsAllowedPayloadDir(rel)) { badReason = "dir:" + rel; continue; }
            ListTree(root, rel, files, badReason, strict);
        } else {
            if (strict && !IsAllowedPayloadFile(rel)) { badReason = "file:" + rel; continue; }
            files.push_back(rel);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

unsigned long long FileSize(const std::wstring& p) {
    WIN32_FILE_ATTRIBUTE_DATA a{}; if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a)) return 0;
    return (static_cast<unsigned long long>(a.nFileSizeHigh) << 32) | a.nFileSizeLow;
}

bool HashFile(const std::wstring& path, std::string& hex) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    Sha256 s; bool ok = s.ok(); std::vector<BYTE> buf(256 * 1024);
    while (ok) { DWORD n = 0; if (!ReadFile(f, buf.data(), static_cast<DWORD>(buf.size()), &n, nullptr)) { ok = false; break; } if (!n) break; ok = s.Update(buf.data(), n); }
    CloseHandle(f);
    return ok && s.Final(hex);
}

// Retry a few times: antivirus scanners and Explorer briefly hold files.
bool MoveRetry(const std::wstring& from, const std::wstring& to) {
    for (int i = 0; i < 8; ++i) {
        if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH)) return true;
        Sleep(200);
    }
    return false;
}

bool CanWriteTo(const std::wstring& dir) {
    const std::wstring probe = dir + L"\\.bc_write_test";
    HANDLE f = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    CloseHandle(f); return true;
}

// ---- main app process handling ----
std::vector<DWORD> RunningApp(const std::wstring& exePath) {
    std::vector<DWORD> pids;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0); if (snap == INVALID_HANDLE_VALUE) return pids;
    PROCESSENTRY32W pe{}; pe.dwSize = sizeof pe;
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        if (_wcsicmp(pe.szExeFile, L"BLACK_CORE.exe") != 0) continue;
        HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID); if (!p) { pids.push_back(pe.th32ProcessID); continue; }   // can't inspect: assume it is ours (safer)
        wchar_t img[MAX_PATH]{}; DWORD n = MAX_PATH;
        if (QueryFullProcessImageNameW(p, 0, img, &n) && _wcsicmp(img, exePath.c_str()) == 0) pids.push_back(pe.th32ProcessID);
        CloseHandle(p);
    }
    CloseHandle(snap); return pids;
}
struct EnumCtx { std::vector<DWORD> pids; };
BOOL CALLBACK CloseWindows(HWND w, LPARAM lp) {
    auto* c = reinterpret_cast<EnumCtx*>(lp); DWORD pid = 0; GetWindowThreadProcessId(w, &pid);
    if (std::find(c->pids.begin(), c->pids.end(), pid) != c->pids.end()) PostMessageW(w, WM_CLOSE, 0, 0);
    return TRUE;
}
// Ask nicely (WM_CLOSE) and wait up to 10 s. Never force-kills: the app may be mid-transaction.
bool CloseMainApp(const std::wstring& exePath) {
    EnumCtx ctx; ctx.pids = RunningApp(exePath); if (ctx.pids.empty()) return true;
    Log("installer_closing_app", std::to_string(ctx.pids.size()));
    EnumWindows(CloseWindows, reinterpret_cast<LPARAM>(&ctx));
    for (int i = 0; i < 50; ++i) { Sleep(200); if (RunningApp(exePath).empty()) return true; }
    return false;
}

bool ExtractZip(const std::wstring& zip, const std::wstring& dest) {
    wchar_t sys[MAX_PATH]{}; if (!GetSystemDirectoryW(sys, MAX_PATH)) return false;
    const std::wstring tar = std::wstring(sys) + L"\\tar.exe";   // bsdtar ships with Windows 10 1803+ / 11; refuses ".." and absolute paths by default
    if (!Exists(tar)) return false;
    std::wstring cmd = L"\"" + tar + L"\" -xf \"" + zip + L"\" -C \"" + dest + L"\"";
    std::vector<wchar_t> buf(cmd.begin(), cmd.end()); buf.push_back(0);
    STARTUPINFOW si{}; si.cb = sizeof si; PROCESS_INFORMATION pi{};
    if (!CreateProcessW(tar.c_str(), buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
    DWORD w = WaitForSingleObject(pi.hProcess, 120000), code = 1;
    if (w == WAIT_TIMEOUT) TerminateProcess(pi.hProcess, 1);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return w == WAIT_OBJECT_0 && code == 0;
}

// ---- journal ----
struct Entry { std::string rel; bool hadOld = false; unsigned long long size = 0; bool isNew = false; };
struct Journal { std::string state, from, to, staging; std::vector<Entry> entries; };

bool SaveJournal(const Journal& j) {
    Json o = Json::object(); o.set("state", j.state); o.set("from", j.from); o.set("to", j.to); o.set("app", Narrow(AppDir()));
    Json arr = Json::array();
    for (const auto& e : j.entries) { Json x = Json::object(); x.set("rel", e.rel); x.set("hadOld", e.hadOld); x.set("size", e.size); x.set("isNew", e.isNew); arr.push(x); }
    o.set("entries", arr);
    return WriteFileAtomic(JournalPath(), o.dump());
}
bool LoadJournal(Journal& j) {
    std::string txt; Json o;
    if (!ReadFileText(JournalPath(), txt) || !Json::parse(txt, o, 1u << 20) || !o.isObject()) return false;
    j.state = o.getString("state"); j.from = o.getString("from"); j.to = o.getString("to");
    if (o.getString("app") != Narrow(AppDir())) return false;   // journal belongs to another install location
    const Json* a = o.find("entries"); j.entries.clear();
    if (a && a->isArray()) for (size_t i = 0; i < a->size(); ++i) {
        Entry e; e.rel = a->at(i).getString("rel"); e.hadOld = a->at(i).getBool("hadOld"); e.isNew = a->at(i).getBool("isNew");
        if (!IsAllowedPayloadFile(e.rel)) return false;   // never act on a tampered journal
        j.entries.push_back(e);
    }
    return true;
}

// Reverse every entry. Idempotent. Returns true if the app dir is back to its old state.
bool Rollback(const Journal& j) {
    const std::wstring app = AppDir(); bool ok = true;
    for (const auto& e : j.entries) {
        const std::wstring target = app + L"\\" + W(e.rel), old = target + L".bcold";
        if (Exists(old)) {
            if (Exists(target)) { SetFileAttributesW(target.c_str(), FILE_ATTRIBUTE_NORMAL); DeleteFileW(target.c_str()); }
            if (!MoveRetry(old, target)) { ok = false; Log("installer_rollback_fail", e.rel); }
        } else if (!e.hadOld && Exists(target)) {
            if (!DeleteFileW(target.c_str())) { ok = false; Log("installer_rollback_fail", e.rel); }   // file that did not exist before
        }
        // else: this entry was never touched
    }
    return ok;
}

void CleanOld(const std::wstring& dir) {
    WIN32_FIND_DATAW fd{}; HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd); if (h == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring n = fd.cFileName; if (n == L"." || n == L"..") continue;
        if (IsReparse(fd.dwFileAttributes)) continue;
        const std::wstring full = dir + L"\\" + n;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { if (n == L"web") CleanOld(full); }
        else if (n.size() > 6 && n.compare(n.size() - 6, 6, L".bcold") == 0) { SetFileAttributesW(full.c_str(), FILE_ATTRIBUTE_NORMAL); DeleteFileW(full.c_str()); }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

bool CopyFileChecked(const std::wstring& from, const std::wstring& to) {
    EnsureParent(to);
    if (!CopyFileW(from.c_str(), to.c_str(), FALSE)) return false;
    return FileSize(from) == FileSize(to);
}

void PruneBackups(const std::wstring& keepDir) {
    // keep the 3 most recent backup folders (by creation time)
    const std::wstring root = SubDir(L"backups"); struct B { std::wstring p; ULONGLONG t; }; std::vector<B> v;
    WIN32_FIND_DATAW fd{}; HANDLE h = FindFirstFileW((root + L"\\*").c_str(), &fd); if (h == INVALID_HANDLE_VALUE) return;
    do { const std::wstring n = fd.cFileName; if (n == L"." || n == L".." || !(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        v.push_back({ root + L"\\" + n, (static_cast<ULONGLONG>(fd.ftCreationTime.dwHighDateTime) << 32) | fd.ftCreationTime.dwLowDateTime }); } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(v.begin(), v.end(), [](const B& a, const B& b) { return a.t > b.t; });
    for (size_t i = 3; i < v.size(); ++i) if (_wcsicmp(v[i].p.c_str(), keepDir.c_str()) != 0) RemoveTree(v[i].p);
}

} // namespace

bool Installer_Recover() {
    Journal j; bool rolled = false;
    if (LoadJournal(j) && (j.state == "installing" || j.state == "rollback_failed")) {
        Log("installer_recover_start", j.to);
        const bool ok = Rollback(j);
        j.state = ok ? "rolled_back" : "rollback_failed"; SaveJournal(j);
        Updater_HistoryAdd(j.from, j.to, ok ? "rolled_back" : "rollback_failed", "interrupted install recovered at start");
        rolled = true;
    }
    if (!Exists(JournalPath()) || (LoadJournal(j) && j.state != "installing" && j.state != "rollback_failed")) { CleanOld(AppDir()); }
    return rolled;
}

Json Installer_Install(const StageFn& cb, std::string& err) {
    auto stage = [&](const char* s) { if (cb) cb(s); Log("installer_stage", s); };
    const std::wstring app = AppDir(), appExe = app + L"\\BLACK_CORE.exe";

    // ---- 0) preconditions ----
    std::string ver, sha; std::wstring zip;
    if (!Updater_GetVerified(ver, sha, zip)) { err = "NOT_VERIFIED"; return Json(); }
    Version cur, tgt;
    if (!ParseVersion(BC_APP_VERSION, cur) || !ParseVersion(ver, tgt) || !CanInstallVersion(cur, tgt)) { err = "DOWNGRADE"; return Json(); }
    if (!SafeSegment(ver)) { err = "BAD_PACKAGE"; return Json(); }
    if (!CanWriteTo(app)) { err = "NO_WRITE_ACCESS"; return Json(); }
    { Journal old; if (LoadJournal(old) && (old.state == "installing" || old.state == "rollback_failed")) { err = "ROLLBACK_FAILED"; return Json(); } }   // an earlier failure must be resolved first

    // ---- 1) re-verify the zip right before use ----
    stage("verifying");
    { std::string actual; if (!HashFile(zip, actual) || actual != sha) { err = "HASH_MISMATCH"; Log("installer_rehash_mismatch", ver); return Json(); } }

    // ---- 2) close the main app (graceful only) ----
    stage("closing");
    if (!CloseMainApp(appExe)) { err = "APP_RUNNING"; return Json(); }

    // ---- 3) extract to staging + validate against the allowlist ----
    stage("extracting");
    const std::wstring stagingDir = SubDir(L"updates") + L"\\" + Widen(ver) + L"\\staging";
    RemoveTree(stagingDir); EnsureParent(stagingDir + L"\\x"); CreateDirectoryW(stagingDir.c_str(), nullptr);
    if (!ExtractZip(zip, stagingDir)) { RemoveTree(stagingDir); err = "EXTRACT_FAILED"; return Json(); }
    std::vector<std::string> newFiles; std::string bad;
    ListTree(stagingDir, "", newFiles, bad, true);
    auto has = [&](const char* f) { return std::find(newFiles.begin(), newFiles.end(), f) != newFiles.end(); };
    if (!bad.empty() || !has("BLACK_CORE.exe") || !has("BLACK_CORE_Launcher.exe") || !has("web/index.html") || !has("web/launcher.html")) {
        Log("installer_bad_package", bad); RemoveTree(stagingDir); err = "BAD_PACKAGE"; return Json();
    }

    // ---- 4) backup the current version ----
    stage("backup");
    const std::wstring backupDir = SubDir(L"backups") + L"\\" + Widen(BC_APP_VERSION) + L"_" + std::to_wstring(static_cast<long long>(std::time(nullptr)));
    CreateDirectoryW(backupDir.c_str(), nullptr);
    std::vector<std::string> oldFiles;
    { std::string ignore; ListTree(app, "", oldFiles, ignore, false); }
    oldFiles.erase(std::remove_if(oldFiles.begin(), oldFiles.end(), [](const std::string& r) { return !IsAllowedPayloadFile(r); }), oldFiles.end());   // only files the installer owns
    for (const auto& r : oldFiles) {
        if (!CopyFileChecked(app + L"\\" + W(r), backupDir + L"\\" + W(r))) { Log("installer_backup_fail", r); RemoveTree(backupDir); RemoveTree(stagingDir); err = "BACKUP_FAILED"; return Json(); }
    }
    PruneBackups(backupDir);

    // ---- 5) journal, then swap ----
    stage("installing");
    Journal j; j.state = "installing"; j.from = BC_APP_VERSION; j.to = ver;
    std::vector<std::string> all = newFiles;
    for (const auto& r : oldFiles) if (std::find(all.begin(), all.end(), r) == all.end()) all.push_back(r);   // old files missing from the new package get removed (renamed to .bcold)
    for (const auto& r : all) {
        Entry e; e.rel = r; e.hadOld = std::find(oldFiles.begin(), oldFiles.end(), r) != oldFiles.end();
        e.isNew = std::find(newFiles.begin(), newFiles.end(), r) != newFiles.end();
        if (e.isNew) e.size = FileSize(stagingDir + L"\\" + W(r));
        j.entries.push_back(e);
    }
    if (!SaveJournal(j)) { RemoveTree(stagingDir); err = "DISK_ERROR"; return Json(); }

    bool ok = true; std::string failedAt;
    for (const auto& e : j.entries) {
        const std::wstring target = app + L"\\" + W(e.rel), old = target + L".bcold", src = stagingDir + L"\\" + W(e.rel);
        if (e.hadOld && Exists(target)) { SetFileAttributesW(target.c_str(), FILE_ATTRIBUTE_NORMAL); if (!MoveRetry(target, old)) { ok = false; failedAt = e.rel; break; } }
        if (e.isNew) {
            EnsureParent(target);
            if (!MoveRetry(src, target) || FileSize(target) != e.size) { ok = false; failedAt = e.rel; break; }
        }
    }

    // ---- 6) test launch (the new BLACK_CORE.exe must stay alive for 6 s) ----
    std::string failCode = "INSTALL_FAILED";
    if (ok) {
        stage("testing");
        SHELLEXECUTEINFOW sei{}; sei.cbSize = sizeof sei; sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC; sei.lpVerb = L"open";
        const std::wstring newExe = appExe; sei.lpFile = newExe.c_str(); sei.lpDirectory = app.c_str(); sei.nShow = SW_SHOWNORMAL;
        if (!ShellExecuteExW(&sei) || !sei.hProcess) { ok = false; failedAt = "launch"; failCode = "TEST_FAILED"; }
        else {
            const DWORD w = WaitForSingleObject(sei.hProcess, 6000);
            if (w != WAIT_TIMEOUT) { DWORD code = 0; GetExitCodeProcess(sei.hProcess, &code); ok = false; failedAt = "exited:" + std::to_string(code); failCode = "TEST_FAILED"; }
            CloseHandle(sei.hProcess);
        }
    }

    // ---- 7) success or rollback ----
    if (!ok) {
        Log("installer_failed", failedAt);
        if (failCode == "TEST_FAILED") CloseMainApp(appExe);   // make sure a half-started new build does not lock its files
        const bool rb = Rollback(j);
        j.state = rb ? "rolled_back" : "rollback_failed"; SaveJournal(j);
        Updater_HistoryAdd(j.from, j.to, rb ? "rolled_back" : "rollback_failed", failedAt);
        RemoveTree(stagingDir);
        err = rb ? failCode : "ROLLBACK_FAILED"; return Json();
    }
    j.state = "done"; SaveJournal(j);
    Updater_HistoryAdd(j.from, j.to, "installed", "ok");
    RemoveTree(stagingDir);
    CleanOld(app);   // the running launcher's own .bcold stays locked; Installer_Recover() removes it at next start
    Log("installer_done", ver);
    Json out = Json::object(); out.set("version", ver); out.set("backup", Narrow(backupDir)); out.set("appStarted", true);
    return out;
}
} // namespace bc
