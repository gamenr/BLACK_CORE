// Guarded network configuration engine. Every mutation is allowlisted, snapshotted,
// verified and reversible. No shell is used; netsh receives a quoted argv command line.
#include "network.hpp"
#include "util.hpp"
#include "netconfiglogic.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <icmpapi.h>
#include <algorithm>
#include <cctype>
#include <sstream>
#include <vector>

#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ws2_32.lib")

namespace bc { namespace {
struct NetIf { std::string name, guid; NET_IFINDEX index=0; bool up=false; unsigned mtu=0; std::vector<std::string> dns; };
std::vector<NetIf> Interfaces() {
    std::vector<NetIf> out; ULONG n=16*1024; std::vector<BYTE> b; ULONG rc=ERROR_BUFFER_OVERFLOW;
    for(int i=0;i<5 && rc==ERROR_BUFFER_OVERFLOW;++i){ b.assign(n,0); ULONG z=n; rc=GetAdaptersAddresses(AF_UNSPEC,GAA_FLAG_SKIP_ANYCAST|GAA_FLAG_SKIP_MULTICAST,nullptr,reinterpret_cast<PIP_ADAPTER_ADDRESSES>(b.data()),&z); if(rc==ERROR_BUFFER_OVERFLOW)n=z; }
    if(rc!=NO_ERROR)return out;
    for(auto*a=reinterpret_cast<PIP_ADAPTER_ADDRESSES>(b.data());a;a=a->Next){ if(a->IfType==IF_TYPE_SOFTWARE_LOOPBACK||a->IfType==IF_TYPE_TUNNEL)continue; NetIf x; x.name=Narrow(a->FriendlyName?a->FriendlyName:L""); x.guid=a->AdapterName?a->AdapterName:""; x.index=a->IfIndex; x.up=a->OperStatus==IfOperStatusUp; x.mtu=a->Mtu; MIB_IPINTERFACE_ROW ipRow{};InitializeIpInterfaceEntry(&ipRow);ipRow.Family=AF_INET;ipRow.InterfaceIndex=x.index;if(GetIpInterfaceEntry(&ipRow)==NO_ERROR)x.mtu=ipRow.NlMtu; for(auto*d=a->FirstDnsServerAddress;d;d=d->Next){char ip[64]{}; if(d->Address.lpSockaddr && d->Address.lpSockaddr->sa_family==AF_INET && InetNtopA(AF_INET,&reinterpret_cast<sockaddr_in*>(d->Address.lpSockaddr)->sin_addr,ip,sizeof ip))x.dns.emplace_back(ip);} out.push_back(std::move(x)); }
    return out;
}
bool ValidIPv4(const std::string&s){ IN_ADDR a{}; return IsValidIpv4Literal(s) && InetPtonA(AF_INET,s.c_str(),&a)==1; }
std::wstring QuoteArg(const std::wstring&s){ std::wstring o=L"\""; for(wchar_t c:s){ if(c==L'\\'||c==L'\"')o+=L'\\'; o+=c;} o+=L'\"'; return o; }
bool RunNetsh(const std::vector<std::wstring>&args,std::string&output){
    wchar_t systemDir[MAX_PATH]{};const UINT n=GetSystemDirectoryW(systemDir,MAX_PATH);if(!n||n>=MAX_PATH)return false;
    const std::wstring exe=std::wstring(systemDir)+L"\\netsh.exe";
    std::wstring cmd=QuoteArg(exe); for(const auto&a:args)cmd+=L" "+QuoteArg(a);
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE}; HANDLE rd=nullptr,wr=nullptr; if(!CreatePipe(&rd,&wr,&sa,0))return false; if(!SetHandleInformation(rd,HANDLE_FLAG_INHERIT,0)){CloseHandle(rd);CloseHandle(wr);return false;}
    STARTUPINFOW si{}; si.cb=sizeof(si); si.dwFlags=STARTF_USESTDHANDLES|STARTF_USESHOWWINDOW; si.wShowWindow=SW_HIDE; si.hStdOutput=wr; si.hStdError=wr; si.hStdInput=GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi{}; BOOL ok=CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi); CloseHandle(wr); if(!ok){CloseHandle(rd);return false;}
    DWORD wait=WaitForSingleObject(pi.hProcess,15000); if(wait==WAIT_TIMEOUT){TerminateProcess(pi.hProcess,ERROR_TIMEOUT);WaitForSingleObject(pi.hProcess,2000);} char buf[1024]; DWORD got=0; while(ReadFile(rd,buf,sizeof(buf),&got,nullptr)&&got)output.append(buf,got); CloseHandle(rd); DWORD code=1; GetExitCodeProcess(pi.hProcess,&code); CloseHandle(pi.hThread);CloseHandle(pi.hProcess); return wait==WAIT_OBJECT_0 && code==0;
}
std::wstring InterfaceRegPath(const std::string&guid){ return L"SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters\\Interfaces\\"+Widen(guid); }
std::string RegString(HKEY root,const std::wstring&path,const wchar_t*name){ wchar_t b[2048]{};DWORD n=sizeof(b),t=0; if(RegGetValueW(root,path.c_str(),name,RRF_RT_REG_SZ|RRF_SUBKEY_WOW6464KEY,&t,b,&n)!=ERROR_SUCCESS)return {}; return Narrow(b); }
std::vector<std::string> SplitDns(const std::string&s){std::vector<std::string>v;std::istringstream in(s);std::string x;while(in>>x)v.push_back(x);return v;}
std::wstring RestorePath(const char*kind,const std::string&guid={}){std::wstring safe;for(char c:guid)if(std::isxdigit(static_cast<unsigned char>(c)))safe+=static_cast<wchar_t>(c);return SubDir(L"network")+L"\\restore-"+Widen(kind)+(safe.empty()?L"":L"-"+safe)+L".json";}
bool SaveRestore(const char*kind,const std::string&guid,const Json&j){return WriteFileAtomic(RestorePath(kind,guid),j.dump());}
std::string ReadTcpLevel(){std::string out;if(!RunNetsh({L"interface",L"tcp",L"show",L"global"},out))return {};return ParseTcpAutoTuningLevel(out);}
bool ReadMtu(NET_IFINDEX idx,ULONG& mtu){MIB_IPINTERFACE_ROW row{};InitializeIpInterfaceEntry(&row);row.Family=AF_INET;row.InterfaceIndex=idx;if(GetIpInterfaceEntry(&row)!=NO_ERROR)return false;mtu=row.NlMtu;return true;}
bool SetMtu(NET_IFINDEX idx,ULONG mtu){MIB_IPINTERFACE_ROW row{};InitializeIpInterfaceEntry(&row);row.Family=AF_INET;row.InterfaceIndex=idx;if(GetIpInterfaceEntry(&row)!=NO_ERROR)return false;row.NlMtu=mtu;return SetIpInterfaceEntry(&row)==NO_ERROR;}
const NetIf* FindIf(const std::vector<NetIf>&v,const std::string&guid){for(const auto&x:v)if(x.guid==guid)return &x;return nullptr;}
} // namespace

Json Net_ConfigSnapshot(){Json out=Json::object(),arr=Json::array();for(const auto&i:Interfaces()){Json x=Json::object();x.set("name",i.name);x.set("guid",i.guid);x.set("ifIndex",static_cast<unsigned>(i.index));x.set("up",i.up);x.set("mtu",i.mtu);Json d=Json::array();for(const auto&s:i.dns)d.push(Json(s));x.set("dns",d);arr.push(x);}out.set("adapters",arr);const auto tcp=ReadTcpLevel();out.set("tcpAutoTuning",tcp.empty()?"unknown_or_unreadable":tcp);out.set("tcpReadable",!tcp.empty());out.set("elevated",IsElevated());out.set("dnsScope","IPv4 only in this release; IPv6 DNS remains unchanged");out.set("mtuScope","IPv4 interface MTU; IPv6 MTU remains unchanged");return out;}

Json Net_ApplyConfig(const Json&args,std::string&err){
    if(!IsElevated()){err="NEEDS_ADMIN";return Json();}const std::string action=args.getString("action");Json result=Json::object();
    if(action=="dns"){
        const std::string guid=args.getString("guid");auto all=Interfaces();const NetIf*i=FindIf(all,guid);if(!i){err="ADAPTER_NOT_FOUND";return Json();}if(!i->up){err="ADAPTER_DOWN";return Json();}const Json*sv=args.find("servers");if(!sv||!sv->isArray()||sv->size()<1||sv->size()>4){err="BAD_DNS_LIST";return Json();}std::vector<std::string>servers;for(size_t n=0;n<sv->size();++n){if(!sv->at(n).isString()){err="DNS_IPV4_INVALID";return Json();}const std::string ip=sv->at(n).asString();if(!ValidIPv4(ip)){err="DNS_IPV4_INVALID";return Json();}if(std::find(servers.begin(),servers.end(),ip)!=servers.end()){err="DNS_DUPLICATE";return Json();}servers.push_back(ip);}if(!IsValidDnsServerList(servers)){err="BAD_DNS_LIST";return Json();}
        const auto rp=InterfaceRegPath(guid);const std::string oldStatic=RegString(HKEY_LOCAL_MACHINE,rp,L"NameServer");const std::string oldDhcp=RegString(HKEY_LOCAL_MACHINE,rp,L"DhcpNameServer");Json snap=Json::object();snap.set("action","dns");snap.set("guid",guid);snap.set("name",i->name);snap.set("oldMode",oldStatic.empty()?"dhcp":"static");snap.set("oldDns",oldStatic.empty()?oldDhcp:oldStatic);if(!SaveRestore("dns",guid,snap)){err="RESTORE_POINT_WRITE_FAILED";return Json();}
        std::string output;std::vector<std::wstring>cmd={L"interface",L"ipv4",L"set",L"dnsservers",L"name="+Widen(i->name),L"source=static",L"address="+Widen(servers[0]),L"register=primary",L"validate=no"};if(!RunNetsh(cmd,output)){Json rb=Json::object();rb.set("action","dns");rb.set("guid",guid);std::string re;Net_RestoreConfig(rb,re);err=re.empty()?"DNS_APPLY_FAILED_ROLLED_BACK":"DNS_APPLY_FAILED_ROLLBACK_FAILED";return Json();}for(size_t n=1;n<servers.size();++n){output.clear();if(!RunNetsh({L"interface",L"ipv4",L"add",L"dnsservers",L"name="+Widen(i->name),L"address="+Widen(servers[n]),L"index="+std::to_wstring(n+1),L"validate=no"},output)){Json rb=Json::object();rb.set("action","dns");rb.set("guid",guid);std::string re;Net_RestoreConfig(rb,re);err=re.empty()?"DNS_SECONDARY_FAILED_ROLLED_BACK":"DNS_SECONDARY_FAILED_ROLLBACK_FAILED";return Json();}}
        auto verified=Interfaces();const NetIf*after=FindIf(verified,guid);bool dnsOk=after!=nullptr;for(const auto&server:servers)if(!after||std::find(after->dns.begin(),after->dns.end(),server)==after->dns.end())dnsOk=false;if(!dnsOk){Json rb=Json::object();rb.set("action","dns");rb.set("guid",guid);std::string re;Net_RestoreConfig(rb,re);err=re.empty()?"DNS_VERIFY_FAILED_ROLLED_BACK":"DNS_VERIFY_FAILED_ROLLBACK_FAILED";return Json();}
        result.set("action",action);result.set("adapter",i->name);result.set("servers",sv->size());result.set("restorePoint",Narrow(RestorePath("dns",guid)));result.set("verified",true);result.set("requiresReconnect",true);return result;
    }
    if(action=="mtu"){
        const std::string guid=args.getString("guid");auto all=Interfaces();const NetIf*i=FindIf(all,guid);if(!i){err="ADAPTER_NOT_FOUND";return Json();}if(!i->up){err="ADAPTER_DOWN";return Json();}const int v=static_cast<int>(args.getNumber("value",0));if(!IsValidIpv4Mtu(v)){err="MTU_OUT_OF_RANGE";return Json();}ULONG oldMtu=0;if(!ReadMtu(i->index,oldMtu)){err="MTU_READ_FAILED";return Json();}Json snap=Json::object();snap.set("action","mtu");snap.set("guid",guid);snap.set("ifIndex",static_cast<unsigned>(i->index));snap.set("oldMtu",static_cast<unsigned>(oldMtu));if(!SaveRestore("mtu",guid,snap)){err="RESTORE_POINT_WRITE_FAILED";return Json();}if(!SetMtu(i->index,static_cast<ULONG>(v))){err="MTU_APPLY_FAILED";return Json();}MIB_IPINTERFACE_ROW verify{};InitializeIpInterfaceEntry(&verify);verify.Family=AF_INET;verify.InterfaceIndex=i->index;if(GetIpInterfaceEntry(&verify)!=NO_ERROR||verify.NlMtu!=static_cast<ULONG>(v)){ULONG restoredMtu=0;const bool rb=SetMtu(i->index,oldMtu)&&ReadMtu(i->index,restoredMtu)&&restoredMtu==oldMtu;err=rb?"MTU_VERIFY_FAILED_ROLLED_BACK":"MTU_VERIFY_FAILED_ROLLBACK_FAILED";return Json();}result.set("action",action);result.set("adapter",i->name);result.set("oldMtu",static_cast<unsigned>(oldMtu));result.set("newMtu",v);result.set("restorePoint",Narrow(RestorePath("mtu",guid)));return result;
    }
    if(action=="tcp"){
        const std::string level=args.getString("value");if(!IsAllowedTcpAutoTuningLevel(level)){err="TCP_LEVEL_INVALID";return Json();}const std::string old=ReadTcpLevel();if(old.empty()){err="TCP_AUTOTUNING_READ_UNSUPPORTED_FAIL_CLOSED";return Json();}Json snap=Json::object();snap.set("action","tcp");snap.set("oldLevel",old);if(!SaveRestore("tcp","",snap)){err="RESTORE_POINT_WRITE_FAILED";return Json();}std::string output;if(!RunNetsh({L"interface",L"tcp",L"set",L"global",L"autotuninglevel="+Widen(level)},output)){err="TCP_AUTOTUNING_APPLY_FAILED";return Json();}const std::string now=ReadTcpLevel();if(now!=level){const bool rb=RunNetsh({L"interface",L"tcp",L"set",L"global",L"autotuninglevel="+Widen(old)},output)&&ReadTcpLevel()==old;err=rb?"TCP_AUTOTUNING_VERIFY_FAILED_ROLLED_BACK":"TCP_AUTOTUNING_VERIFY_FAILED_ROLLBACK_FAILED";return Json();}result.set("action",action);result.set("oldLevel",old);result.set("newLevel",level);result.set("restorePoint",Narrow(RestorePath("tcp")));return result;
    }
    err="UNKNOWN_NETWORK_ACTION";return Json();
}

Json Net_RestoreConfig(const Json& args, std::string& err) {
    if (!IsElevated()) { err = "NEEDS_ADMIN"; return Json(); }
    const std::string action = args.getString("action"), guid = args.getString("guid");
    if (action != "dns" && action != "mtu" && action != "tcp") { err = "BAD_RESTORE_ACTION"; return Json(); }
    const std::string pathGuid = action == "tcp" ? std::string() : guid;
    std::string raw;
    if (!ReadFileText(RestorePath(action.c_str(), pathGuid), raw)) { err = "NETWORK_RESTORE_POINT_NOT_FOUND"; return Json(); }
    Json snap;
    if (!Json::parse(raw, snap, 64 * 1024) || !snap.isObject()) { err = "NETWORK_RESTORE_POINT_INVALID"; return Json(); }
    std::string output;
    if (action == "dns") {
        const auto all = Interfaces(); const NetIf* iface = FindIf(all, guid);
        if (!iface || snap.getString("guid") != guid) { err = "ADAPTER_NOT_FOUND"; return Json(); }
        std::vector<std::string> expected;
        if (snap.getString("oldMode") == "dhcp") {
            if (!RunNetsh({L"interface", L"ipv4", L"set", L"dnsservers", L"name=" + Widen(iface->name), L"source=dhcp"}, output)) { err = "DNS_RESTORE_FAILED"; return Json(); }
        } else {
            expected = SplitDns(snap.getString("oldDns"));
            if (expected.empty()) { err = "DNS_RESTORE_DATA_INVALID"; return Json(); }
            for (const auto& ip : expected) if (!ValidIPv4(ip)) { err = "DNS_RESTORE_DATA_INVALID"; return Json(); }
            if (!RunNetsh({L"interface", L"ipv4", L"set", L"dnsservers", L"name=" + Widen(iface->name), L"source=static", L"address=" + Widen(expected[0]), L"register=primary", L"validate=no"}, output)) { err = "DNS_RESTORE_FAILED"; return Json(); }
            for (size_t n = 1; n < expected.size(); ++n) {
                if (!RunNetsh({L"interface", L"ipv4", L"add", L"dnsservers", L"name=" + Widen(iface->name), L"address=" + Widen(expected[n]), L"index=" + std::to_wstring(n + 1), L"validate=no"}, output)) { err = "DNS_RESTORE_SECONDARY_FAILED"; return Json(); }
            }
        }
        const auto check = Interfaces(); const NetIf* restored = FindIf(check, guid);
        if (!restored || restored->dns.empty()) { err = "DNS_RESTORE_VERIFY_FAILED"; return Json(); }
        for (const auto& ip : expected) if (std::find(restored->dns.begin(), restored->dns.end(), ip) == restored->dns.end()) { err = "DNS_RESTORE_VERIFY_FAILED"; return Json(); }
    } else if (action == "mtu") {
        const auto all = Interfaces(); const NetIf* iface = FindIf(all, guid);
        if (!iface) { err = "ADAPTER_NOT_FOUND"; return Json(); }
        const ULONG oldMtu = static_cast<ULONG>(snap.getNumber("oldMtu"));
        if (!SetMtu(iface->index, oldMtu)) { err = "MTU_RESTORE_FAILED"; return Json(); }
        ULONG verified = 0;
        if (!ReadMtu(iface->index, verified) || verified != oldMtu) { err = "MTU_RESTORE_VERIFY_FAILED"; return Json(); }
    } else {
        const std::string old = snap.getString("oldLevel");
        if (old.empty() || !IsAllowedTcpAutoTuningLevel(old) || ReadTcpLevel().empty()) { err = "TCP_RESTORE_UNSUPPORTED"; return Json(); }
        if (!RunNetsh({L"interface", L"tcp", L"set", L"global", L"autotuninglevel=" + Widen(old)}, output) || ReadTcpLevel() != old) { err = "TCP_RESTORE_FAILED"; return Json(); }
    }
    Json out = Json::object(); out.set("restored", true); out.set("action", action); return out;
}

Json Net_PathMtu(const Json&args,std::string&err){const std::string target=args.getString("target");if(!ValidIPv4(target)){err="TARGET_IPV4_REQUIRED";return Json();}WSADATA wsa{};if(WSAStartup(MAKEWORD(2,2),&wsa)!=0){err="WSA_FAILED";return Json();}struct WsaCleanup{~WsaCleanup(){WSACleanup();}} cleanup;IN_ADDR dst{};if(InetPtonA(AF_INET,target.c_str(),&dst)!=1){err="TARGET_IPV4_REQUIRED";return Json();}HANDLE h=IcmpCreateFile();if(h==INVALID_HANDLE_VALUE){err="ICMP_UNAVAILABLE";return Json();}int lo=548,hi=1472,best=-1;bool inconclusive=false;std::vector<char>payload(1472,'B');IP_OPTION_INFORMATION opt{};opt.Ttl=64;opt.Flags=IP_FLAG_DF;for(int n=0;n<12&&lo<=hi;++n){int mid=(lo+hi)/2;std::vector<char> replyBuf(sizeof(ICMP_ECHO_REPLY)+static_cast<size_t>(mid));auto* reply=reinterpret_cast<ICMP_ECHO_REPLY*>(replyBuf.data());DWORD rc=IcmpSendEcho(h,dst.S_un.S_addr,payload.data(),static_cast<WORD>(mid),&opt,reply,static_cast<DWORD>(replyBuf.size()),1200);if(rc&&reply->Status==IP_SUCCESS){best=mid;lo=mid+1;}else if(rc&&reply->Status==IP_PACKET_TOO_BIG){hi=mid-1;}else{inconclusive=true;break;}}IcmpCloseHandle(h);Json out=Json::object();out.set("target",target);out.set("conclusive",!inconclusive&&best>=0);if(!inconclusive&&best>=0){out.set("maxPayloadBytes",best);out.set("estimatedIpv4Mtu",best+28);}else out.set("state","icmp_filtered_or_no_reply_inconclusive");out.set("note","DF probes only; ICMP filtering/timeouts are reported as inconclusive, not treated as an MTU limit.");return out;}

} // namespace bc
