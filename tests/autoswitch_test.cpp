#include "../src/autoswitchlogic.hpp"
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d\n", __LINE__); std::exit(1); } } while (0)
int main() {
    using namespace bc;
    CHECK(GameProfileForExe(L"FiveM_b3095_GTAProcess.exe") == "fivem");
    CHECK(GameProfileForExe(L"VALORANT-Win64-Shipping.exe") == "valorant");
    CHECK(GameProfileForExe(L"RiotClientServices.exe").empty());
    AutoSession s;
    CHECK(Tick(s, false, {"fivem"}) == AutoAction::None);
    CHECK(Tick(s, true, {"fivem"}) == AutoAction::Apply);
    s.profile = "fivem";
    CHECK(Tick(s, true, {}) == AutoAction::None);
    CHECK(Tick(s, true, {"fivem"}) == AutoAction::None && s.misses == 0);
    Tick(s, true, {}); Tick(s, true, {});
    CHECK(Tick(s, true, {}) == AutoAction::Revert);
    s.blocked = true; CHECK(Tick(s, true, {}) == AutoAction::None);
    s.blocked = false; CHECK(Tick(s, false, {"fivem"}) == AutoAction::Revert);
    std::puts("PASS");
}
