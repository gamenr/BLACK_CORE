// Minimal, dependency-free JSON (UTF-8). Strict parser with depth/size limits.
#pragma once
#include <string>
#include <vector>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cmath>

namespace bc {

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool v) : type_(Type::Bool), b_(v) {}
    Json(int v) : type_(Type::Number), n_(v) {}
    Json(unsigned v) : type_(Type::Number), n_(v) {}
    Json(long long v) : type_(Type::Number), n_(static_cast<double>(v)) {}
    Json(unsigned long long v) : type_(Type::Number), n_(static_cast<double>(v)) {}
    Json(double v) : type_(Type::Number), n_(v) {}
    Json(const char* v) : type_(Type::String), s_(v ? v : "") {}
    Json(std::string v) : type_(Type::String), s_(std::move(v)) {}

    static Json array() { Json j; j.type_ = Type::Array; return j; }
    static Json object() { Json j; j.type_ = Type::Object; return j; }

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isBool() const { return type_ == Type::Bool; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isString() const { return type_ == Type::String; }
    bool isArray() const { return type_ == Type::Array; }
    bool isObject() const { return type_ == Type::Object; }

    bool asBool(bool d = false) const { return isBool() ? b_ : d; }
    double asNumber(double d = 0) const { return isNumber() ? n_ : d; }
    const std::string& asString() const { return s_; }  // empty if not a string
    size_t size() const { return isArray() ? arr_.size() : keys_.size(); }

    // Object access
    Json& set(const std::string& key, Json v) {
        if (type_ != Type::Object) { *this = object(); }
        for (size_t i = 0; i < keys_.size(); ++i)
            if (keys_[i] == key) { vals_[i] = std::move(v); return vals_[i]; }
        keys_.push_back(key); vals_.push_back(std::move(v));
        return vals_.back();
    }
    const Json* find(const std::string& key) const {
        if (type_ != Type::Object) return nullptr;
        for (size_t i = 0; i < keys_.size(); ++i) if (keys_[i] == key) return &vals_[i];
        return nullptr;
    }
    std::string getString(const std::string& key, const std::string& d = "") const {
        const Json* j = find(key); return (j && j->isString()) ? j->s_ : d;
    }
    double getNumber(const std::string& key, double d = 0) const {
        const Json* j = find(key); return (j && j->isNumber()) ? j->n_ : d;
    }
    bool getBool(const std::string& key, bool d = false) const {
        const Json* j = find(key); return (j && j->isBool()) ? j->b_ : d;
    }
    const std::vector<std::string>& keys() const { return keys_; }
    const Json& valueAt(size_t i) const { return vals_[i]; }

    // Array access
    Json& push(Json v) {
        if (type_ != Type::Array) { *this = array(); }
        arr_.push_back(std::move(v)); return arr_.back();
    }
    const Json& at(size_t i) const { return arr_[i]; }
    Json& mutAt(size_t i) { return arr_[i]; }
    bool popBack() { if (arr_.empty()) return false; arr_.pop_back(); return true; }

    std::string dump() const { std::string out; write(out); return out; }

    // Returns false on any error. Never throws.
    static bool parse(const std::string& text, Json& out, size_t maxBytes = 1u << 20) {
        if (text.size() > maxBytes) return false;
        Parser p{ text.data(), text.data() + text.size() };
        p.ws();
        Json v;
        if (!p.value(v, 0)) return false;
        p.ws();
        if (p.cur != p.end) return false;
        out = std::move(v);
        return true;
    }

private:
    Type type_ = Type::Null;
    bool b_ = false;
    double n_ = 0;
    std::string s_;
    std::vector<Json> arr_;
    std::vector<std::string> keys_;
    std::vector<Json> vals_;

    static void escape(const std::string& s, std::string& out) {
        out += '"';
        for (unsigned char c : s) {
            switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20) { char buf[8]; std::snprintf(buf, sizeof buf, "\\u%04x", c); out += buf; }
                else out += static_cast<char>(c);
            }
        }
        out += '"';
    }

    void write(std::string& out) const {
        switch (type_) {
        case Type::Null: out += "null"; break;
        case Type::Bool: out += b_ ? "true" : "false"; break;
        case Type::Number: {
            if (!std::isfinite(n_)) { out += "null"; break; }
            char buf[40];
            if (n_ == std::floor(n_) && std::fabs(n_) < 9e15) std::snprintf(buf, sizeof buf, "%.0f", n_);
            else std::snprintf(buf, sizeof buf, "%.6g", n_);
            out += buf; break;
        }
        case Type::String: escape(s_, out); break;
        case Type::Array:
            out += '[';
            for (size_t i = 0; i < arr_.size(); ++i) { if (i) out += ','; arr_[i].write(out); }
            out += ']'; break;
        case Type::Object:
            out += '{';
            for (size_t i = 0; i < keys_.size(); ++i) {
                if (i) out += ',';
                escape(keys_[i], out); out += ':'; vals_[i].write(out);
            }
            out += '}'; break;
        }
    }

    struct Parser {
        const char* cur; const char* end;
        void ws() { while (cur < end && (*cur == ' ' || *cur == '\t' || *cur == '\n' || *cur == '\r')) ++cur; }
        bool lit(const char* s) {
            const char* p = cur;
            while (*s) { if (p >= end || *p != *s) return false; ++p; ++s; }
            cur = p; return true;
        }
        static void utf8(unsigned cp, std::string& o) {
            if (cp < 0x80) o += static_cast<char>(cp);
            else if (cp < 0x800) { o += static_cast<char>(0xC0 | (cp >> 6)); o += static_cast<char>(0x80 | (cp & 0x3F)); }
            else if (cp < 0x10000) { o += static_cast<char>(0xE0 | (cp >> 12)); o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); o += static_cast<char>(0x80 | (cp & 0x3F)); }
            else { o += static_cast<char>(0xF0 | (cp >> 18)); o += static_cast<char>(0x80 | ((cp >> 12) & 0x3F)); o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); o += static_cast<char>(0x80 | (cp & 0x3F)); }
        }
        bool hex4(unsigned& v) {
            if (end - cur < 4) return false;
            v = 0;
            for (int i = 0; i < 4; ++i) {
                char c = *cur++; v <<= 4;
                if (c >= '0' && c <= '9') v |= c - '0';
                else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
                else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
                else return false;
            }
            return true;
        }
        bool str(std::string& o) {
            if (cur >= end || *cur != '"') return false;
            ++cur;
            while (cur < end) {
                unsigned char c = static_cast<unsigned char>(*cur++);
                if (c == '"') return true;
                if (c < 0x20) return false;
                if (c != '\\') { o += static_cast<char>(c); continue; }
                if (cur >= end) return false;
                char e = *cur++;
                switch (e) {
                case '"': o += '"'; break; case '\\': o += '\\'; break; case '/': o += '/'; break;
                case 'b': o += '\b'; break; case 'f': o += '\f'; break; case 'n': o += '\n'; break;
                case 'r': o += '\r'; break; case 't': o += '\t'; break;
                case 'u': {
                    unsigned cp;
                    if (!hex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (end - cur < 6 || cur[0] != '\\' || cur[1] != 'u') return false;
                        cur += 2; unsigned lo;
                        if (!hex4(lo) || lo < 0xDC00 || lo > 0xDFFF) return false;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) return false;
                    utf8(cp, o); break;
                }
                default: return false;
                }
            }
            return false;
        }
        bool value(Json& out, int depth) {
            if (depth > 32 || cur >= end) return false;
            char c = *cur;
            if (c == '{') {
                ++cur; out = Json::object(); ws();
                if (cur < end && *cur == '}') { ++cur; return true; }
                for (;;) {
                    ws(); std::string k; if (!str(k)) return false;
                    ws(); if (cur >= end || *cur++ != ':') return false;
                    ws(); Json v; if (!value(v, depth + 1)) return false;
                    out.set(k, std::move(v)); ws();
                    if (cur >= end) return false;
                    if (*cur == ',') { ++cur; continue; }
                    if (*cur == '}') { ++cur; return true; }
                    return false;
                }
            }
            if (c == '[') {
                ++cur; out = Json::array(); ws();
                if (cur < end && *cur == ']') { ++cur; return true; }
                for (;;) {
                    ws(); Json v; if (!value(v, depth + 1)) return false;
                    out.push(std::move(v)); ws();
                    if (cur >= end) return false;
                    if (*cur == ',') { ++cur; continue; }
                    if (*cur == ']') { ++cur; return true; }
                    return false;
                }
            }
            if (c == '"') { std::string s; if (!str(s)) return false; out = Json(std::move(s)); return true; }
            if (lit("true")) { out = Json(true); return true; }
            if (lit("false")) { out = Json(false); return true; }
            if (lit("null")) { out = Json(); return true; }
            // number
            const char* start = cur;
            if (cur < end && *cur == '-') ++cur;
            if (cur >= end || !(*cur >= '0' && *cur <= '9')) return false;
            if (*cur == '0') ++cur; else while (cur < end && *cur >= '0' && *cur <= '9') ++cur;
            if (cur < end && *cur == '.') { ++cur; if (cur >= end || !(*cur >= '0' && *cur <= '9')) return false; while (cur < end && *cur >= '0' && *cur <= '9') ++cur; }
            if (cur < end && (*cur == 'e' || *cur == 'E')) {
                ++cur; if (cur < end && (*cur == '+' || *cur == '-')) ++cur;
                if (cur >= end || !(*cur >= '0' && *cur <= '9')) return false;
                while (cur < end && *cur >= '0' && *cur <= '9') ++cur;
            }
            out = Json(std::strtod(std::string(start, cur).c_str(), nullptr));
            return true;
        }
    };
};

} // namespace bc
