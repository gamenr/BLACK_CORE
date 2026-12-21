#include "../src/netconfiglogic.hpp"
#include <cassert>
#include <iostream>
int main(){
    using namespace bc;
    assert(IsValidIpv4Literal("1.1.1.1"));assert(IsValidIpv4Literal("255.255.255.255"));
    assert(!IsValidIpv4Literal("256.1.1.1"));assert(!IsValidIpv4Literal("1.1.1"));assert(!IsValidIpv4Literal("1.1.1.1.1"));assert(!IsValidIpv4Literal("1..1.1"));assert(!IsValidIpv4Literal("01.1.1.1"));assert(!IsValidIpv4Literal("1.1.1.-1"));
    assert(IsValidDnsServerList({"1.1.1.1","1.0.0.1"}));assert(!IsValidDnsServerList({}));assert(!IsValidDnsServerList({"1.1.1.1","1.1.1.1"}));assert(!IsValidDnsServerList({"::1"}));assert(!IsValidDnsServerList({"1.1.1.1","2.2.2.2","3.3.3.3","4.4.4.4","5.5.5.5"}));
    assert(IsValidIpv4Mtu(576));assert(IsValidIpv4Mtu(1500));assert(IsValidIpv4Mtu(9000));assert(!IsValidIpv4Mtu(575));assert(!IsValidIpv4Mtu(9001));
    assert(IsAllowedTcpAutoTuningLevel("normal"));assert(IsAllowedTcpAutoTuningLevel("highlyrestricted"));assert(!IsAllowedTcpAutoTuningLevel("automatic"));
    assert(ParseTcpAutoTuningLevel("Receive Window Auto-Tuning Level : normal\r\n")=="normal");assert(ParseTcpAutoTuningLevel("Receive Window Auto-Tuning Level : Restricted\r\n")=="restricted");assert(ParseTcpAutoTuningLevel("Niveau de réglage automatique : normal").empty());assert(ParseTcpAutoTuningLevel("Auto-Tuning Level : unknown").empty());
    std::cout<<"network config logic tests passed\n";
}
