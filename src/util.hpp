// Windows helpers: UTF-8 <-> UTF-16, app data paths, logging, privilege check.
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#include <string>
#include <fstream>
#include <ctime>
#include <mutex>
#include "json.hpp"
#include "compat.hpp"

namespace bc {

inline std::wstring Widen(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
inline std::string Narrow(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

inline std::wstring DataDir() {
    static std::wstring dir = [] {
        wchar_t* p = nullptr; std::wstring d;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)) && p) d = p;
        if (p) CoTaskMemFree(p);
        if (d.empty()) d = L".";
        d += L"\\BLACK_CORE";
        CreateDirectoryW(d.c_str(), nullptr);
        return d;
    }();
    return dir;
}
inline std::wstring SubDir(const wchar_t* name) {
    std::wstring d = DataDir() + L"\\" + name;
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}

inline bool IsElevated() {
    HANDLE tok = nullptr; bool r = false;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) {
        TOKEN_ELEVATION e{}; DWORD sz = sizeof e;
        if (GetTokenInformation(tok, TokenElevation, &e, sizeof e, &sz)) r = e.TokenIsElevated != 0;
        CloseHandle(tok);
    }
    return r;
}

// Windows build + EditionID (cached). build == 0 means "could not be detected".
inline BuildInfo GetBuildInfo() {
    static const BuildInfo info = [] {
        BuildInfo b;
        typedef LONG (WINAPI* RtlGetVersionFn)(OSVERSIONINFOW*);
        OSVERSIONINFOW vi{}; vi.dwOSVersionInfoSize = sizeof vi;
        if (HMODULE nt = GetModuleHandleW(L"ntdll.dll"))
            if (auto fn = reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(GetProcAddress(nt, "RtlGetVersion"))))
                if (fn(&vi) == 0) b.build = static_cast<unsigned>(vi.dwBuildNumber);
        wchar_t ed[64]{}; DWORD sz = sizeof ed;
        if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"EditionID", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, ed, &sz) == ERROR_SUCCESS)
            b.edition = Narrow(ed);
        return b;
    }();
    return info;
}

// Structured JSON-lines log, size-capped (rotates at 1 MB).
inline void Log(const char* event, const std::string& detail = "") {
    static std::mutex m; std::lock_guard<std::mutex> lock(m);
    std::wstring dir = SubDir(L"logs"), path = dir + L"\\app.log";
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa) && fa.nFileSizeLow > (1u << 20))
        MoveFileExW(path.c_str(), (dir + L"\\app.old.log").c_str(), MOVEFILE_REPLACE_EXISTING);
    Json j = Json::object();
    j.set("t", static_cast<long long>(std::time(nullptr))); j.set("event", event); j.set("detail", detail);
    std::ofstream f(path.c_str(), std::ios::app | std::ios::binary);
    if (f) f << j.dump() << "\n";
}

inline bool ReadFileText(const std::wstring& path, std::string& out) {
    std::ifstream f(path.c_str(), std::ios::binary); if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()); return true;
}
// Atomic write: temp file + MoveFileEx, so a crash never leaves a half-written file.
inline bool WriteFileAtomic(const std::wstring& path, const std::string& data) {
    std::wstring tmp = path + L".tmp";
    { std::ofstream f(tmp.c_str(), std::ios::binary | std::ios::trunc); if (!f) return false; f.write(data.data(), static_cast<std::streamsize>(data.size())); if (!f) return false; }
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

} // namespace bc
