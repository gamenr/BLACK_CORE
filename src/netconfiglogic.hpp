// Portable validation/parsing helpers for the guarded Network Engine.
#pragma once
#include <string>
#include <vector>
#include <algorithm>
#include <iterator>
#include <cctype>

namespace bc {
inline bool IsValidIpv4Literal(const std::string& value) {
    unsigned parts=0; size_t start=0;
    while(start<=value.size()) {
        const size_t end=value.find('.',start); const size_t stop=end==std::string::npos?value.size():end;
        if(stop==start || stop-start>3 || ++parts>4)return false;
        unsigned n=0;
        for(size_t i=start;i<stop;++i){const unsigned char c=static_cast<unsigned char>(value[i]);if(!std::isdigit(c))return false;n=n*10u+static_cast<unsigned>(c-'0');if(n>255)return false;}
        if(stop-start>1&&value[start]=='0')return false;
        if(end==std::string::npos) break;
        start=end+1;
    }
    return parts==4;
}
inline bool IsValidDnsServerList(const std::vector<std::string>& servers) {
    if(servers.empty()||servers.size()>4)return false;
    for(size_t i=0;i<servers.size();++i){if(!IsValidIpv4Literal(servers[i]))return false;for(size_t j=0;j<i;++j)if(servers[i]==servers[j])return false;}
    return true;
}
inline bool IsValidIpv4Mtu(int mtu){return mtu>=576&&mtu<=9000;}
inline bool IsAllowedTcpAutoTuningLevel(const std::string& value){
    static const char* levels[]={"disabled","highlyrestricted","restricted","normal","experimental"};
    return std::find_if(std::begin(levels),std::end(levels),[&](const char*x){return value==x;})!=std::end(levels);
}
inline std::string ParseTcpAutoTuningLevel(const std::string& output){
    std::string lower=output;std::transform(lower.begin(),lower.end(),lower.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
    const auto p=lower.find("auto-tuning level");if(p==std::string::npos)return {};const auto colon=lower.find(':',p);if(colon==std::string::npos)return {};
    size_t a=colon+1;while(a<lower.size()&&std::isspace(static_cast<unsigned char>(lower[a])))++a;size_t b=a;while(b<lower.size()&&!std::isspace(static_cast<unsigned char>(lower[b])))++b;
    const std::string value=lower.substr(a,b-a);return IsAllowedTcpAutoTuningLevel(value)?value:std::string();
}
} // namespace bc
