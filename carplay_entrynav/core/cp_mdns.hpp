// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Minimal, dependency-free mDNS / DNS-SD responder for CarPlay (_airplay._tcp.local.) over USB NCM.
#ifndef CP_ENTRYNAV_CORE_MDNS_HPP
#define CP_ENTRYNAV_CORE_MDNS_HPP

#include <stdint.h>

#include <string>
#include <vector>

namespace cp {

struct MdnsServiceConfig {
    std::string hostLabel;     // e.g. "BMW-EntryNav2" -> "BMW-EntryNav2.local."
    std::string instanceName;  // e.g. "BMW EntryNav2"
    std::string deviceId;      // e.g. "00:11:22:33:44:55"
    std::string model;         // e.g. "ENAVEVO"
    std::string srcVers;       // e.g. "220.68"
    uint64_t features;         // e.g. 0x1E5F or 0x39F7
    uint32_t flags;            // e.g. 0x44
    uint16_t port;             // e.g. 7000
    uint8_t ipv4[4];           // e.g. {169, 254, 20, 15}
    bool hasIpv6;
    uint8_t ipv6[16];          // optional link-local fe80::...

    MdnsServiceConfig()
        : hostLabel("BMW-EntryNav2"),
          instanceName("BMW EntryNav2"),
          deviceId("00:11:22:33:44:55"),
          model("ENAVEVO"),
          srcVers("220.68"),
          features(0x1E5F),
          flags(0x44),
          port(7000),
          hasIpv6(false) {
        ipv4[0] = 169;
        ipv4[1] = 254;
        ipv4[2] = 20;
        ipv4[3] = 15;
        for (int i = 0; i < 16; ++i) ipv6[i] = 0;
    }
};

// Builds an unsolicited mDNS announcement packet containing PTR, SRV, TXT, and A (plus AAAA if configured)
// for _airplay._tcp.local. and _services._dns-sd._udp.local.
std::vector<uint8_t> buildMdnsAnnouncement(const MdnsServiceConfig& cfg);

// Inspects an incoming mDNS query packet (UDP port 5353). If it asks for _airplay._tcp.local.,
// _services._dns-sd._udp.local., <instance>._airplay._tcp.local., or <host>.local., builds a DNS-SD
// response packet and returns true. Otherwise returns false.
bool handleMdnsQuery(const uint8_t* query, size_t len, const MdnsServiceConfig& cfg, std::vector<uint8_t>& outResp);

}  // namespace cp

#endif  // CP_ENTRYNAV_CORE_MDNS_HPP
