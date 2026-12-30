#include "../src/cleanlogic.hpp"
#include <cstdio>
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d\n", __LINE__); return 1; } } while (0)
int main() {
    using namespace bc;
    CHECK(IsInside(L"C:\\U\\Temp", L"c:\\u\\temp\\a.tmp"));
    CHECK(!IsInside(L"C:\\U\\Temp", L"C:\\U\\TempX\\a"));
    CHECK(!IsInside(L"C:\\U\\Temp", L"C:\\U\\Downloads\\a"));
    CHECK(!IsInside(L"C:\\U\\Temp", L"C:\\U\\Temp"));
    CHECK(!IsInside(L"", L"\\a"));
    const unsigned long long h = 36000000000ULL;
    CHECK(OldEnough(0, 0, 25 * h, 24));
    CHECK(!OldEnough(24 * h, 0, 25 * h, 24));
    std::puts("PASS");
}
