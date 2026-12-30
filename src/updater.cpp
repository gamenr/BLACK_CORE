// Update engine (Phase 1): check GitHub Releases, download with progress, verify SHA-256.
// The download URL is NEVER taken from JavaScript; it comes from the GitHub API response and must point into this repo's releases.
// A file without a matching checksum is never accepted.
#include "updater.hpp"
#include "updatelogic.hpp"
#include "sha256.hpp"
#include "config.hpp"
#include <winhttp.h>
#include <mutex>

namespace bc {
namespace {

struct Release {
    bool valid = false, newer = false;
    std::string tag, version, notes, published, assetName, assetUrl, digest, sumsUrl;
    unsigned long long assetSize = 0;
} g_rel;
std::mutex g_mx;
struct Verified { std::string version, sha256; std::wstring path; } g_verified;   // guarded by g_mx

std::string ReadSkipped() {
    std::string txt; Json j;
    if (!ReadFileText(DataDir() + L"\\skipped.json", txt) || !Json::parse(txt, j, 4096) || !j.isObject()) return "";
    const std::string v = j.getString("version"); Version x; return ParseVersion(v, x) ? v : "";
}

struct WH { HINTERNET h = nullptr; explicit WH(HINTERNET x = nullptr) : h(x) {} ~WH() { if (h) WinHttpCloseHandle(h); } WH(const WH&) = delete; WH& operator=(const WH&) = delete; };

using Sink = std::function<bool(const BYTE*, DWORD)>;
// One HTTPS GET, streaming. Returns false and sets err to a short code on failure.
bool Fetch(const std::string& url, const char* accept, const Sink& sink, std::string& err, const std::atomic<bool>* cancel, unsigned long long* contentLen) {
    const std::wstring wurl = Widen(url);
    wchar_t host[256]{}, path[2048]{}, extra[1024]{};
    URL_COMPONENTSW uc{}; uc.dwStructSize = sizeof uc;
    uc.lpszHostName = host; uc.dwHostNameLength = 256; uc.lpszUrlPath = path; uc.dwUrlPathLength = 2048; uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = 1024;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) { err = "BAD_URL"; return false; }

    WH ses(WinHttpOpen(L"BLACK-CORE-Launcher/" L"0.3", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!ses.h) { err = "NETWORK_ERROR"; return false; }
    DWORD protos = 0x00000800 /*TLS1.2*/ | 0x00002000 /*TLS1.3*/;
    if (!WinHttpSetOption(ses.h, WINHTTP_OPTION_SECURE_PROTOCOLS, &protos, sizeof protos)) { protos = 0x00000800; WinHttpSetOption(ses.h, WINHTTP_OPTION_SECURE_PROTOCOLS, &protos, sizeof protos); }
    // Keep cancellation responsive even when a peer stalls during a read.
    WinHttpSetTimeouts(ses.h, 10000, 10000, 10000, 5000);
    WH con(WinHttpConnect(ses.h, host, uc.nPort, 0)); if (!con.h) { err = "NETWORK_ERROR"; return false; }
    const std::wstring target = std::wstring(path) + extra;
    WH req(WinHttpOpenRequest(con.h, L"GET", target.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (!req.h) { err = "NETWORK_ERROR"; return false; }
    std::wstring hdr = L"Accept: " + Widen(accept) + L"\r\n";
    if (_wcsicmp(host, L"api.github.com") == 0) hdr += L"X-GitHub-Api-Version: 2022-11-28\r\n";
    if (cancel && cancel->load()) { err = "CANCELLED"; return false; }
    if (!WinHttpSendRequest(req.h, hdr.c_str(), static_cast<DWORD>(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(req.h, nullptr)) {
        err = (cancel && cancel->load()) ? "CANCELLED" : "NETWORK_ERROR"; return false;
    }

    DWORD status = 0, sz = sizeof status;
    WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
    if (status == 404) { err = "NO_RELEASE"; return false; }
    if (status == 403 || status == 429) { err = "RATE_LIMITED"; return false; }
    if (status != 200) { err = "HTTP_" + std::to_string(status); return false; }
    // after redirects we must still be on HTTPS
    wchar_t finalUrl[2100]{}; DWORD fl = sizeof finalUrl;
    if (WinHttpQueryOption(req.h, WINHTTP_OPTION_URL, finalUrl, &fl) && _wcsnicmp(finalUrl, L"https://", 8) != 0) { err = "INSECURE_REDIRECT"; return false; }
    if (contentLen) {
        wchar_t cl[32]{}; DWORD cs = sizeof cl;
        *contentLen = WinHttpQueryHeaders(req.h, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, cl, &cs, WINHTTP_NO_HEADER_INDEX) ? static_cast<unsigned long long>(_wtoi64(cl)) : 0;
    }
    std::vector<BYTE> buf(64 * 1024);
    for (;;) {
        if (cancel && cancel->load()) { err = "CANCELLED"; return false; }
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req.h, &avail)) { err = (cancel && cancel->load()) ? "CANCELLED" : "NETWORK_ERROR"; return false; }
        if (!avail) break;
        DWORD n = avail < buf.size() ? avail : static_cast<DWORD>(buf.size()), got = 0;
        if (!WinHttpReadData(req.h, buf.data(), n, &got)) { err = (cancel && cancel->load()) ? "CANCELLED" : "NETWORK_ERROR"; return false; }
        if (!got) break;
        if (!sink(buf.data(), got)) { if (err.empty()) err = "ABORTED"; return false; }
    }
    return true;
}

bool FetchText(const std::string& url, const char* accept, size_t cap, std::string& out, std::string& err, const std::atomic<bool>* cancel = nullptr) {
    out.clear();
    return Fetch(url, accept, [&](const BYTE* p, DWORD n) { if (out.size() + n > cap) { err = "RESPONSE_TOO_LARGE"; return false; } out.append(reinterpret_cast<const char*>(p), n); return true; }, err, cancel, nullptr);
}
std::string RepoStr() { return BC_UPDATE_REPO; }
} // namespace

Json Updater_Info() {
    Json j = Json::object(); const std::string repo = RepoStr();
    j.set("version", BC_APP_VERSION); j.set("channel", "Stable"); j.set("engine", "C++ Native");
    j.set("configured", ValidRepo(repo) && !IsPlaceholderRepo(repo));
    wchar_t exe[MAX_PATH]{}; GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring dir(exe); dir = dir.substr(0, dir.find_last_of(L"\\/"));
    j.set("appPresent", GetFileAttributesW((dir + L"\\BLACK_CORE.exe").c_str()) != INVALID_FILE_ATTRIBUTES);
    return j;
}

Json Updater_Check(std::string& err) {
    const std::string repo = RepoStr();
    if (!ValidRepo(repo) || IsPlaceholderRepo(repo)) { err = "NOT_CONFIGURED"; return Json(); }
    std::string body;
    if (!FetchText("https://api.github.com/repos/" + repo + "/releases/latest", "application/vnd.github+json", 3u << 20, body, err)) return Json();
    Json r; if (!Json::parse(body, r, 3u << 20) || !r.isObject()) { err = "BAD_RESPONSE"; return Json(); }

    Release rel; rel.tag = r.getString("tag_name"); Version lv, cv;
    if (!ParseVersion(rel.tag, lv) || !ParseVersion(BC_APP_VERSION, cv)) { err = "BAD_RESPONSE"; return Json(); }
    rel.version = VersionString(lv); rel.newer = CompareVersion(lv, cv) > 0 && !lv.pre;
    rel.notes = TruncateUtf8(r.getString("body"), 4000); rel.published = r.getString("published_at");
    const Json* assets = r.find("assets");
    if (assets && assets->isArray()) {
        for (size_t i = 0; i < assets->size(); ++i) {
            const Json& a = assets->at(i); const std::string name = a.getString("name"), url = a.getString("browser_download_url");
            if (!IsAllowedDownloadUrl(url, repo)) continue;
            if (name == BC_ASSET_NAME) { rel.assetName = name; rel.assetUrl = url; rel.assetSize = static_cast<unsigned long long>(a.getNumber("size")); rel.digest = a.getString("digest"); }
            else if (name == BC_SUMS_NAME) rel.sumsUrl = url;
        }
    }
    rel.valid = true;
    Json out = Json::object();
    out.set("current", BC_APP_VERSION); out.set("latest", rel.version); out.set("tag", rel.tag); out.set("newer", rel.newer);
    out.set("notes", rel.notes); out.set("published", rel.published);
    out.set("skipped", rel.newer && ReadSkipped() == rel.version);
    out.set("hasAsset", !rel.assetUrl.empty()); out.set("assetSizeMb", double(rel.assetSize) / 1048576.0);
    std::string dg; out.set("hasChecksum", !rel.sumsUrl.empty() || ParseDigest(rel.digest, dg));
    { std::lock_guard<std::mutex> lk(g_mx); g_rel = rel; }
    Log("update_check", rel.tag + (rel.newer ? " newer" : " current"));
    return out;
}

Json Updater_Download(const ProgressFn& cb, const std::atomic<bool>& cancel, std::string& err) {
    Release rel; { std::lock_guard<std::mutex> lk(g_mx); rel = g_rel; }
    if (!rel.valid || !rel.newer) { err = "NO_UPDATE"; return Json(); }
    if (rel.assetUrl.empty()) { err = "NO_ASSET"; return Json(); }
    if (!SafeSegment(rel.version) || !SafeSegment(rel.assetName)) { err = "BAD_RESPONSE"; return Json(); }

    // 1) expected checksum: SHA256SUMS.txt and/or GitHub's asset digest. If both exist they must agree. If none: refuse.
    if (cancel.load()) { err = "CANCELLED"; return Json(); }
    std::string fromSums, fromDigest;
    if (!rel.sumsUrl.empty()) { std::string txt; if (FetchText(rel.sumsUrl, "text/plain", 65536, txt, err, &cancel)) ParseSha256Sums(txt, rel.assetName, fromSums); else if (err == "CANCELLED") return Json(); else err.clear(); }
    if (cancel.load()) { err = "CANCELLED"; return Json(); }
    ParseDigest(rel.digest, fromDigest);
    if (!fromSums.empty() && !fromDigest.empty() && fromSums != fromDigest) { err = "CHECKSUM_CONFLICT"; return Json(); }
    const std::string expected = !fromSums.empty() ? fromSums : fromDigest;
    if (expected.empty()) { err = "NO_CHECKSUM"; return Json(); }

    // 2) stream to <file>.part while hashing the exact bytes written
    const std::wstring dir = SubDir(L"updates") + L"\\" + Widen(rel.version);
    if (!CreateDirectoryW(dir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) { err = "DISK_ERROR"; return Json(); }
    const std::wstring finalPath = dir + L"\\" + Widen(rel.assetName), partPath = finalPath + L".part";
    HANDLE f = CreateFileW(partPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) { err = "DISK_ERROR"; return Json(); }
    Sha256 sha; if (!sha.ok()) { CloseHandle(f); DeleteFileW(partPath.c_str()); err = "HASH_UNAVAILABLE"; return Json(); }

    unsigned long long bytes = 0, total = 0, lastBytes = 0; ULONGLONG lastTick = GetTickCount64(); double speed = 0;
    auto sink = [&](const BYTE* p, DWORD n) {
        DWORD w = 0; if (!WriteFile(f, p, n, &w, nullptr) || w != n) { err = "DISK_ERROR"; return false; }
        sha.Update(p, n); bytes += n;
        ULONGLONG now = GetTickCount64();
        if (now - lastTick >= 120) { double inst = double(bytes - lastBytes) * 1000.0 / double(now - lastTick); speed = speed == 0 ? inst : speed * 0.7 + inst * 0.3; lastTick = now; lastBytes = bytes;
            if (cb) cb({ bytes, total ? total : rel.assetSize, speed }); }
        return true;
    };
    bool ok = Fetch(rel.assetUrl, "application/octet-stream", sink, err, &cancel, &total);
    if (ok && cancel.load()) { ok = false; err = "CANCELLED"; }
    if (ok && !FlushFileBuffers(f)) { ok = false; err = "DISK_ERROR"; }
    CloseHandle(f);
    if (!ok) { DeleteFileW(partPath.c_str()); return Json(); }
    const unsigned long long progressTotal = total ? total : rel.assetSize;
    const ULONGLONG elapsed = GetTickCount64() - lastTick;
    if (speed <= 0.0 && elapsed > 0) speed = double(bytes) * 1000.0 / double(elapsed);
    if (cb) cb({ bytes, progressTotal, speed });

    // 3) verify size + SHA-256; only then promote .part -> final
    if (rel.assetSize && bytes != rel.assetSize) { DeleteFileW(partPath.c_str()); err = "SIZE_MISMATCH"; Log("update_size_mismatch", rel.tag); return Json(); }
    std::string actual; if (!sha.Final(actual)) { DeleteFileW(partPath.c_str()); err = "HASH_UNAVAILABLE"; return Json(); }
    if (actual != expected) { DeleteFileW(partPath.c_str()); err = "HASH_MISMATCH"; Log("update_hash_mismatch", rel.tag); return Json(); }
    if (!MoveFileExW(partPath.c_str(), finalPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) { DeleteFileW(partPath.c_str()); err = "DISK_ERROR"; return Json(); }

    Json meta = Json::object(); meta.set("version", rel.version); meta.set("asset", rel.assetName); meta.set("sha256", actual);
    meta.set("size", static_cast<unsigned long long>(bytes)); meta.set("verifiedAt", static_cast<long long>(std::time(nullptr)));
    meta.set("checksumSource", !fromSums.empty() ? (fromDigest.empty() ? "SHA256SUMS" : "SHA256SUMS+digest") : "digest");
    WriteFileAtomic(dir + L"\\verified.json", meta.dump());
    { std::lock_guard<std::mutex> lk(g_mx); g_verified = { rel.version, actual, finalPath }; }
    Log("update_downloaded_verified", rel.tag);
    Json out = Json::object(); out.set("version", rel.version); out.set("sha256", actual); out.set("size", static_cast<unsigned long long>(bytes)); out.set("path", Narrow(finalPath));
    return out;
}

bool Updater_GetVerified(std::string& version, std::string& sha256, std::wstring& zipPath) {
    std::lock_guard<std::mutex> lk(g_mx);
    if (g_verified.version.empty()) return false;
    version = g_verified.version; sha256 = g_verified.sha256; zipPath = g_verified.path; return true;
}

Json Updater_SkipCurrent(std::string& err) {
    std::string ver; { std::lock_guard<std::mutex> lk(g_mx); if (g_rel.valid && g_rel.newer) ver = g_rel.version; }
    if (ver.empty()) { err = "NO_UPDATE"; return Json(); }
    Json j = Json::object(); j.set("version", ver); j.set("at", static_cast<long long>(std::time(nullptr)));
    if (!WriteFileAtomic(DataDir() + L"\\skipped.json", j.dump())) { err = "DISK_ERROR"; return Json(); }
    Updater_HistoryAdd(BC_APP_VERSION, ver, "skipped");
    Log("update_skipped", ver);
    Json out = Json::object(); out.set("skipped", ver); return out;
}
Json Updater_ClearSkip() {
    DeleteFileW((DataDir() + L"\\skipped.json").c_str());
    Json out = Json::object(); out.set("skipped", ""); return out;
}

namespace {
std::mutex g_histMx;
Json LoadHistory() {
    std::string txt; Json j;
    if (ReadFileText(DataDir() + L"\\update_history.json", txt) && Json::parse(txt, j, 1u << 20) && j.isArray()) return j;
    return Json::array();
}
}
void Updater_HistoryAdd(const std::string& from, const std::string& to, const std::string& result, const std::string& detail) {
    std::lock_guard<std::mutex> lk(g_histMx);
    Json old = LoadHistory(), neu = Json::array();
    Json e = Json::object(); e.set("t", static_cast<long long>(std::time(nullptr))); e.set("from", from); e.set("to", to); e.set("result", result);
    e.set("detail", TruncateUtf8(detail, 300));
    neu.push(e);
    for (size_t i = 0; i < old.size() && neu.size() < 50; ++i) neu.push(old.at(i));   // newest first, capped
    WriteFileAtomic(DataDir() + L"\\update_history.json", neu.dump());
}
Json Updater_History() { std::lock_guard<std::mutex> lk(g_histMx); return LoadHistory(); }
} // namespace bc
