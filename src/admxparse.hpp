// Regex-free element scan for ADMX/ADML. std::regex with lazy [\s\S]*? recurses per character
// (notably on MSVC) and can fail on real policy files.
#pragma once
#include <string>

namespace bc {

// Finds the next <name ...>body</name> at or after pos. Returns false when there is none.
inline bool NextElement(const std::string& xml, const std::string& name, size_t& pos,
                        std::string& attrs, std::string& body) {
    const std::string open = "<" + name, close = "</" + name + ">";
    while ((pos = xml.find(open, pos)) != std::string::npos) {
        const size_t after = pos + open.size();
        if (after >= xml.size()) return false;
        const char c = xml[after];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n' && c != '>' && c != '/') { pos = after; continue; }
        const size_t gt = xml.find('>', after);
        if (gt == std::string::npos) return false;
        attrs = xml.substr(after, gt - after);
        if (!attrs.empty() && attrs.back() == '/') { attrs.pop_back(); body.clear(); pos = gt + 1; return true; }
        const size_t end = xml.find(close, gt + 1);
        if (end == std::string::npos) return false;
        body = xml.substr(gt + 1, end - gt - 1);
        pos = end + close.size();
        return true;
    }
    return false;
}

} // namespace bc
