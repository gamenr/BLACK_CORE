// Pure, portable (no Windows APIs) update helpers so they can be unit-tested anywhere.
#pragma once
#include <string>
#include <cctype>
#include <vector>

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


// ---- Phase 2: install payload allowlist (portable, unit-tested) ----
// The update zip may only contain BLACK_CORE.exe, BLACK_CORE_Launcher.exe and files under web/.
// Everything is checked on the EXTRACTED tree, so it also catches zip-slip, ADS (":"), reserved device names and odd extensions.
inline std::string NormRel(std::string p) {
    for (auto& c : p) if (c == '\\') c = '/';
    while (p.rfind("./", 0) == 0) p = p.substr(2);
    while (!p.empty() && p.back() == '/') p.pop_back();
    return p;
}
inline bool IsReservedWinName(const std::string& seg) {
    std::string stem = seg.substr(0, seg.find('.'));
    for (auto& c : stem) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL") return true;
    if (stem.size() == 4 && (stem.rfind("COM", 0) == 0 || stem.rfind("LPT", 0) == 0) && stem[3] >= '1' && stem[3] <= '9') return true;
    return false;
}
inline bool SafePathSegment(const std::string& seg) {
    if (seg.empty() || seg.size() > 80 || seg == "." || seg == ".." || seg.back() == '.' || seg.back() == ' ') return false;
    for (char c : seg) if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-')) return false;
    return !IsReservedWinName(seg);
}
inline bool SplitRel(const std::string& rel, std::vector<std::string>& segs) {
    segs.clear(); size_t pos = 0;
    while (pos <= rel.size()) {
        size_t sl = rel.find('/', pos); if (sl == std::string::npos) sl = rel.size();
        segs.push_back(rel.substr(pos, sl - pos)); pos = sl + 1;
    }
    for (const auto& s : segs) if (!SafePathSegment(s)) return false;
    return !segs.empty() && segs.size() <= 4;
}
inline bool HasAllowedWebExt(const std::string& name) {
    size_t dot = name.rfind('.'); if (dot == std::string::npos) return false;
    std::string e = Lower(name.substr(dot + 1));
    for (const char* ok : { "html", "js", "css", "json", "svg", "png", "ico", "woff", "woff2", "txt" }) if (e == ok) return true;
    return false;
}
inline bool IsAllowedPayloadFile(const std::string& relIn) {
    const std::string rel = NormRel(relIn); std::vector<std::string> segs;
    if (rel.empty() || rel.size() > 200 || !SplitRel(rel, segs)) return false;
    if (segs.size() == 1) return segs[0] == "BLACK_CORE.exe" || segs[0] == "BLACK_CORE_Launcher.exe";
    return segs[0] == "web" && HasAllowedWebExt(segs.back());
}
inline bool IsAllowedPayloadDir(const std::string& relIn) {
    const std::string rel = NormRel(relIn); std::vector<std::string> segs;
    if (rel.empty() || rel.size() > 200 || !SplitRel(rel, segs)) return false;
    return segs[0] == "web";
}
// Never install the same or an older version, nor a pre-release.
inline bool CanInstallVersion(const Version& current, const Version& target) { return !target.pre && CompareVersion(target, current) > 0; }

} // namespace bc
