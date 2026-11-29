#include "../src/updatelogic.hpp"
#include <cassert>
#include <iostream>
using namespace bc;
static int cmp(const char* a, const char* b) { Version x, y; assert(ParseVersion(a, x) && ParseVersion(b, y)); return CompareVersion(x, y); }
int main() {
    Version v;
    assert(ParseVersion("v0.3.1", v) && v.major == 0 && v.minor == 3 && v.patch == 1 && !v.pre);
    assert(ParseVersion("1.2", v) && v.patch == 0); assert(ParseVersion("V10.0.7-beta.2", v) && v.pre && v.major == 10);
    assert(ParseVersion("2.0.0+build5", v) && !v.pre);
    for (const char* bad : { "", "v", "abc", "1.", "1..2", "1.2.3.4", "1.2.x", "1.2.3 beta", "-1", "1234567.0" }) assert(!ParseVersion(bad, v));
    assert(cmp("0.3.0", "0.3.1") == -1); assert(cmp("v0.10.0", "v0.9.9") == 1); assert(cmp("1.0.0", "1.0.0") == 0);
    assert(cmp("1.0.0-rc1", "1.0.0") == -1); assert(cmp("1.0", "1.0.0") == 0); assert(cmp("2.0.0", "1.99.99") == 1);

    const std::string h1(64, 'a'), h2 = "0123456789ABCDEF0123456789abcdef0123456789ABCDEF0123456789abcdef";
    std::string sums = h1 + "  other.zip\r\n" + h2 + " *BLACK_CORE_portable_win-x64.zip\r\n\r\ngarbage line\n";
    std::string out; assert(ParseSha256Sums(sums, "BLACK_CORE_portable_win-x64.zip", out)); assert(out == Lower(h2));
    assert(ParseSha256Sums(sums, "other.zip", out) && out == h1);
    assert(!ParseSha256Sums(sums, "missing.zip", out)); assert(!ParseSha256Sums(h1 + "  x.zip.evil", "x.zip", out));
    assert(!ParseSha256Sums("zz" + h1.substr(2) + "  x.zip", "x.zip", out)); assert(ParseSha256Sums(h1 + "  ./x.zip", "x.zip", out));
    assert(ParseDigest("sha256:" + h1, out) && out == h1); assert(!ParseDigest("sha1:" + h1, out)); assert(!ParseDigest("sha256:abc", out));

    assert(ValidRepo("owner/repo")); assert(ValidRepo("My-Org/black_core.v2")); assert(!ValidRepo("owner")); assert(!ValidRepo("a/b/c")); assert(!ValidRepo("a/../b")); assert(!ValidRepo("a b/c")); assert(!ValidRepo("/x"));
    assert(IsPlaceholderRepo("OWNER/REPO")); assert(!IsPlaceholderRepo("me/x"));
    const std::string ok = "https://github.com/me/bc/releases/download/v0.3.1/BLACK_CORE_portable_win-x64.zip";
    assert(IsAllowedDownloadUrl(ok, "me/bc"));
    assert(!IsAllowedDownloadUrl(ok, "me/other")); assert(!IsAllowedDownloadUrl("http://github.com/me/bc/releases/download/v1/x.zip", "me/bc"));
    assert(!IsAllowedDownloadUrl("https://github.com.evil.com/me/bc/releases/download/v1/x.zip", "me/bc"));
    assert(!IsAllowedDownloadUrl("https://github.com/me/bc/releases/download/../../../evil/x.zip", "me/bc"));
    assert(!IsAllowedDownloadUrl("https://github.com/me/bc/releases/download/v1/x.zip?token=1", "me/bc")); assert(!IsAllowedDownloadUrl("https://github.com/me/bc/releases/download/v1", "me/bc"));
    assert(SafeSegment("0.3.1")); assert(!SafeSegment("..")); assert(!SafeSegment("a/b")); assert(!SafeSegment("a\\b")); assert(!SafeSegment(""));
    assert(TruncateUtf8("abc", 10) == "abc"); std::string t = TruncateUtf8("\xE0\xB9\x84\xE0\xB8\x97\xE0\xB8\xA2", 4); assert(t.substr(0, 3) == "\xE0\xB9\x84" && t.size() == 3 + 3);

    // Phase 2: payload allowlist
    for (const char* ok : { "BLACK_CORE.exe", "BLACK_CORE_Launcher.exe", "web/app.js", "web\\launcher.html", "./web/i18n.js", "web/fonts/inter.woff2" }) assert(IsAllowedPayloadFile(ok));
    for (const char* bad : { "", "evil.exe", "BLACK_CORE.exe.bak", "../BLACK_CORE.exe", "web/../BLACK_CORE.exe", "web/..\\x.js", "C:/x.js", "/web/a.js", "web/a.js:stream", "web/a.exe", "web/a.dll", "web/CON.js", "web/nul", "web/a.js.", "web/a b.js", "web", "web/a/b/c/d.js", "BLACK_CORE.EXE2" }) assert(!IsAllowedPayloadFile(bad));
    assert(IsAllowedPayloadDir("web")); assert(IsAllowedPayloadDir("web/fonts")); assert(!IsAllowedPayloadDir("other")); assert(!IsAllowedPayloadDir("web/../x")); assert(!IsAllowedPayloadDir(""));
    { Version c, n, p; ParseVersion("0.4.0", c); ParseVersion("0.4.1", n); ParseVersion("0.4.0", p);
      assert(CanInstallVersion(c, n)); assert(!CanInstallVersion(c, p)); assert(!CanInstallVersion(n, c));
      Version pre; ParseVersion("0.5.0-beta.1", pre); assert(!CanInstallVersion(c, pre)); }
    std::cout << "updatelogic tests OK\n"; return 0;
}
