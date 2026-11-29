// Windows-only: run natively on Windows or under Wine. Verifies the CNG SHA-256 wrapper against known vectors.
#include "../src/sha256.hpp"
#include <cstdio>
using namespace bc;
static bool check(const std::string& in, size_t repeat, const char* expect) {
    Sha256 s; if (!s.ok()) { std::puts("CNG init failed"); return false; }
    for (size_t i = 0; i < repeat; ++i) s.Update(in.data(), in.size());
    std::string h; s.Final(h); bool ok = h == expect; std::printf("%s  %s\n", ok ? "PASS" : "FAIL", h.c_str()); return ok;
}
int main() {
    bool ok = true;
    ok &= check("", 1, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    ok &= check("abc", 1, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    ok &= check("a", 1000000, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");   // multi-update streaming
    std::puts(ok ? "SHA256 OK" : "SHA256 FAILED"); return ok ? 0 : 1;
}
