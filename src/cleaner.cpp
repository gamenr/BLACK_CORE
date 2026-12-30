#include "cleaner.hpp"
#include "cleanlogic.hpp"
#include <shlobj.h>
#include <vector>

namespace bc {
namespace {
struct Root { const char* id; const KNOWNFOLDERID* base; const wchar_t* sub; const wchar_t* pattern; unsigned minHours; };
const Root kRoots[] = {
    { "user_temp",    &FOLDERID_LocalAppData, L"Temp", L"", 24 },
    { "windows_temp", &FOLDERID_Windows,      L"Temp", L"", 24 },
    { "crash_dumps",  &FOLDERID_LocalAppData, L"CrashDumps", L"", 24 },
    { "error_reports",&FOLDERID_LocalAppData, L"Microsoft\\Windows\\WER\\ReportArchive", L"", 24 },
    { "error_reports",&FOLDERID_ProgramData,  L"Microsoft\\Windows\\WER\\ReportArchive", L"", 24 },
    { "shader_cache", &FOLDERID_LocalAppData, L"D3DSCache", L"", 24 },
    { "thumbnails",   &FOLDERID_LocalAppData, L"Microsoft\\Windows\\Explorer", L"thumbcache_", 0 },
};
struct Tally { unsigned long long bytes = 0, files = 0, skipped = 0; };

// Where the handle really points (junctions and links resolved).
std::wstring FinalPath(HANDLE h) {
    std::vector<wchar_t> b(32768);
    const DWORD n = GetFinalPathNameByHandleW(h, b.data(), static_cast<DWORD>(b.size()), FILE_NAME_NORMALIZED);
    return (n && n < b.size()) ? std::wstring(b.data(), n) : std::wstring();
}
HANDLE Open(const std::wstring& p, DWORD access) {
    return CreateFileW(p.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                       FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
}
unsigned long long Ticks(const FILETIME& f) { return (static_cast<unsigned long long>(f.dwHighDateTime) << 32) | f.dwLowDateTime; }

// Check and delete through ONE handle, so a swapped-in junction cannot redirect an elevated delete.
bool DeleteInside(const std::wstring& root, const std::wstring& path) {
    HANDLE h = Open(path, DELETE | FILE_READ_ATTRIBUTES);
    if (h == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION i{};
    bool ok = GetFileInformationByHandle(h, &i) && !(i.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && IsInside(root, FinalPath(h));
    if (ok) { FILE_DISPOSITION_INFO d{ TRUE }; ok = SetFileInformationByHandle(h, FileDispositionInfo, &d, sizeof d) != FALSE; }
    CloseHandle(h); return ok;
}
void Walk(const std::wstring& root, const std::wstring& dir, const Root& r, bool remove, unsigned long long now,
          const std::atomic<bool>& cancel, Tally& t, int depth) {
    WIN32_FIND_DATAW f{};
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring name = f.cFileName;
        if (name == L"." || name == L".." || (f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;   // never follow links
        const std::wstring path = dir + L"\\" + name;
        if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            // folders themselves are left in place: programs may expect them
            if (!*r.pattern && depth < 32) Walk(root, path, r, remove, now, cancel, t, depth + 1);
            continue;
        }
        if (*r.pattern && name.rfind(r.pattern, 0) != 0) continue;
        if (r.minHours && !OldEnough(Ticks(f.ftCreationTime), Ticks(f.ftLastWriteTime), now, r.minHours)) continue;
        const unsigned long long size = (static_cast<unsigned long long>(f.nFileSizeHigh) << 32) | f.nFileSizeLow;
        if (remove && !DeleteInside(root, path)) { ++t.skipped; continue; }   // in use or no permission
        t.bytes += size; ++t.files;
    } while (!cancel.load() && FindNextFileW(h, &f));
    FindClose(h);
}
}

Json Cleaner_Run(const std::string& ids, bool remove, const std::atomic<bool>& cancel) {
    FILETIME ft{}; GetSystemTimeAsFileTime(&ft); const unsigned long long now = Ticks(ft);
    Json out = Json::object(), arr = Json::array(); const std::string list = "," + ids + ",";
    for (const auto& r : kRoots) {
        if (list.find("," + std::string(r.id) + ",") == std::string::npos) continue;
        PWSTR base = nullptr; std::wstring dir;
        if (SUCCEEDED(SHGetKnownFolderPath(*r.base, 0, nullptr, &base)) && base) dir = std::wstring(base) + L"\\" + r.sub;
        if (base) CoTaskMemFree(base);
        Tally t; bool denied = false;
        const DWORD attr = dir.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(dir.c_str());
        // a root that is itself a link (e.g. Temp redirected to another folder) is not touched
        if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_REPARSE_POINT)) {
            HANDLE h = Open(dir, FILE_READ_ATTRIBUTES | FILE_LIST_DIRECTORY);
            if (h == INVALID_HANDLE_VALUE) denied = true;
            else {
                const std::wstring root = FinalPath(h); CloseHandle(h);
                if (!root.empty()) Walk(root, dir, r, remove, now, cancel, t, 0);
            }
        }
        Json o = Json::object(); o.set("id", r.id); o.set("bytes", t.bytes); o.set("files", t.files); o.set("skipped", t.skipped); o.set("denied", denied); arr.push(o);
    }
    if (remove) Log("cleaner_run", ids);
    out.set("results", arr); return out;
}
} // namespace bc
