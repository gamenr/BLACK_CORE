#include "../src/json.hpp"
#include <cassert>
#include <iostream>
using bc::Json;
int main() {
    Json j;
    assert(Json::parse(R"({"id":"a1","cmd":"x","args":{"n":3.5,"t":true,"l":[1,2,"z"]},"u":"\u0e44\u0e17\u0e22\ud83d\ude00"})", j));
    assert(j.getString("id") == "a1");
    assert(j.find("args")->getNumber("n") == 3.5);
    assert(j.find("args")->find("l")->size() == 3);
    assert(j.getString("u") == "\xE0\xB9\x84\xE0\xB8\x97\xE0\xB8\xA2\xF0\x9F\x98\x80");
    Json r = Json::object(); r.set("s", "a\"b\\c\n\x01"); r.set("n", 42); r.set("f", 1.25); r.set("z", nullptr);
    std::string d = r.dump();
    assert(d == R"({"s":"a\"b\\c\n\u0001","n":42,"f":1.25,"z":null})");
    Json back; assert(Json::parse(d, back)); assert(back.getString("s") == std::string("a\"b\\c\n\x01"));
    const char* bad[] = {"", "{", "{\"a\":}", "[1,]", "{\"a\":1,}", "\"\\ud800\"", "01", "1.", "{\"a\" 1}", "[1] x", "\"\x01\"", "nul"};
    for (auto b : bad) { Json t; if (Json::parse(b, t)) { std::cerr << "should fail: " << b << "\n"; return 1; } }
    std::string deep(40, '['); deep += std::string(40, ']'); Json t; assert(!Json::parse(deep, t));
    assert(!Json::parse(std::string(2000, ' ') + "1", t, 1000));
    std::cout << "json tests OK\n"; return 0;
}
