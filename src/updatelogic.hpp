// Pure, portable (no Windows APIs) update helpers so they can be unit-tested anywhere.
#pragma once
#include <string>
#include <cctype>

namespace bc {

struct Version { int major = 0, minor = 0, patch = 0; bool pre = false; };

// Accepts "v1", "1.2", "v1.2.3", "1.2.3-beta.1", "1.2.3+build". Rejects anything else.
inline bool ParseVersion(const std::string& in, Version& out) {
    size_t i = 0;
    if (i < in.size() && (in[i] == 'v' || in[i] == 'V')) ++i;
    int parts[3] = { 0, 0, 0 }; int n = 0;
    for (;;) {
        if (i >= in.size() || !std::isdigit(static_cast<unsigned char>(in[i]))) return false;
        long v = 0; int digits = 0;
        while (i < in.size() && std::isdigit(static_cast<unsigned char>(in[i]))) { v = v * 10 + (in[i] - '0'); if (++digits > 6) return false; ++i; }
        parts[n++] = static_cast<int>(v);
        if (i < in.size() && in[i] == '.') { if (n == 3) return false; ++i; continue; }
        break;
    }
    bool pre = false;
    if (i < in.size()) {
        if (in[i] == '-') pre = true; else if (in[i] != '+') return false;
    }
    out = { parts[0], parts[1], parts[2], pre };
    return true;
}
// -1 a<b, 0 equal, 1 a>b. A pre-release is lower than the same numeric release.
inline int CompareVersion(const Version& a, const Version& b) {
    if (a.major != b.major) return a.major < b.major ? -1 : 1;
    if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
    if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
    if (a.pre != b.pre) return a.pre ? -1 : 1;
    return 0;
}
inline std::string VersionString(const Version& v) { return std::to_string(v.major) + "." + std::to_string(v.minor) + "." + std::to_string(v.patch); }

inline bool IsHex64(const std::string& s) {
    if (s.size() != 64) return false;
    for (char c : s) if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
    return true;
}
inline std::string Lower(std::string s) { for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; }

// SHA256SUMS.txt lines: "<64 hex>  <name>" or "<64 hex> *<name>" (sha256sum / Get-FileHash style). Exact filename match only.
inline bool ParseSha256Sums(const std::string& text, const std::string& filename, std::string& hexOut) {
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos); if (nl == std::string::npos) nl = text.size();
        std::string line = text.substr(pos, nl - pos); pos = nl + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        if (line.size() < 66) continue;
        std::string hex = line.substr(0, 64);
        if (!IsHex64(hex)) continue;
        size_t i = 64; if (i >= line.size() || (line[i] != ' ' && line[i] != '\t')) continue;
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
        if (i < line.size() && line[i] == '*') ++i;
        std::string name = line.substr(i);
        if (name.rfind("./", 0) == 0) name = name.substr(2);
        if (name == filename) { hexOut = Lower(hex); return true; }
    }
    return false;
}
// GitHub asset "digest": "sha256:<hex>"
inline bool ParseDigest(const std::string& d, std::string& hexOut) {
    if (d.rfind("sha256:", 0) != 0) return false;
    std::string h = d.substr(7); if (!IsHex64(h)) return false;
    hexOut = Lower(h); return true;
}

inline bool SafeSegment(const std::string& s) {
    if (s.empty() || s.size() > 64 || s[0] == '.') return false;
    for (char c : s) if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-')) return false;
    return true;
}
// "owner/repo" with GitHub-legal characters only.
inline bool ValidRepo(const std::string& r) {
    size_t slash = r.find('/'); if (slash == std::string::npos || r.find('/', slash + 1) != std::string::npos) return false;
    std::string o = r.substr(0, slash), n = r.substr(slash + 1);
    if (o.empty() || n.empty() || o.size() > 39 || n.size() > 100) return false;
    for (const std::string* p : { &o, &n }) for (char c : *p) if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-')) return false;
    return true;
}
inline bool IsPlaceholderRepo(const std::string& r) { return r == "OWNER/REPO"; }

// A download URL is only trusted if it points into THIS repo's release downloads on github.com.
inline bool IsAllowedDownloadUrl(const std::string& url, const std::string& repo) {
    const std::string prefix = "https://github.com/" + repo + "/releases/download/";
    if (url.size() <= prefix.size() || url.compare(0, prefix.size(), prefix) != 0) return false;
    const std::string tail = url.substr(prefix.size());
    if (tail.find("..") != std::string::npos || tail.find('\\') != std::string::npos || tail.find('?') != std::string::npos ||
        tail.find('#') != std::string::npos || tail.find('@') != std::string::npos || tail.find("//") != std::string::npos) return false;
    return tail.find('/') != std::string::npos;   // <tag>/<asset>
}

// Cut UTF-8 text at <= maxBytes without splitting a character.
inline std::string TruncateUtf8(const std::string& s, size_t maxBytes) {
    if (s.size() <= maxBytes) return s;
    size_t n = maxBytes; while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
    return s.substr(0, n) + "…";
}

} // namespace bc
