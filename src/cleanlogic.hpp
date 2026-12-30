// Portable safety rules for the junk cleaner (no Windows API; unit-tested).
#pragma once
#include <string>
#include <cwctype>
namespace bc {
// True only if file is strictly inside root (case-insensitive, whole path components).
inline bool IsInside(const std::wstring& root, const std::wstring& file) {
    if (root.empty() || file.size() <= root.size() + 1 || file[root.size()] != L'\\') return false;
    for (size_t i = 0; i < root.size(); ++i) if (std::towlower(root[i]) != std::towlower(file[i])) return false;
    return file.find(L"\\..\\") == std::wstring::npos;
}
// Newest of creation / last write (FILETIME ticks): extracted files keep old write times.
inline bool OldEnough(unsigned long long created, unsigned long long written, unsigned long long now, unsigned hours) {
    const unsigned long long newest = created > written ? created : written;
    return now > newest && now - newest >= hours * 36000000000ULL;
}
}
