// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Minimal, dependency-free mDNS / DNS-SD responder for CarPlay (_airplay._tcp.local.) over USB NCM.
#include "cp_mdns.hpp"

#include <cctype>
#include <cstdio>
#include <cstring>

namespace cp {

namespace {

const uint16_t kTypeA = 1;
const uint16_t kTypePtr = 12;
const uint16_t kTypeTxt = 16;
const uint16_t kTypeAaaa = 28;
const uint16_t kTypeSrv = 33;
const uint16_t kTypeAny = 255;

const uint16_t kClassIn = 1;
const uint16_t kClassFlush = 0x8001;

void pushU16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
}

void pushU32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
}

void pushDnsName(std::vector<uint8_t>& out, const std::vector<std::string>& labels) {
    for (size_t i = 0; i < labels.size(); ++i) {
        const size_t n = labels[i].size() > 63 ? 63 : labels[i].size();
        out.push_back(static_cast<uint8_t>(n));
        out.insert(out.end(), labels[i].begin(), labels[i].begin() + n);
    }
    out.push_back(0);
}

void appendTxtKv(std::vector<uint8_t>& txt, const std::string& kv) {
    if (kv.size() > 255) return;
    txt.push_back(static_cast<uint8_t>(kv.size()));
    txt.insert(txt.end(), kv.begin(), kv.end());
}

std::vector<uint8_t> buildTxtRecord(const MdnsServiceConfig& cfg) {
    std::vector<uint8_t> txt;
    char buf[96];
    appendTxtKv(txt, "deviceid=" + cfg.deviceId);
    snprintf(buf, sizeof(buf), "features=0x%llx", static_cast<unsigned long long>(cfg.features));
    appendTxtKv(txt, buf);
    snprintf(buf, sizeof(buf), "flags=0x%x", static_cast<unsigned>(cfg.flags));
    appendTxtKv(txt, buf);
    appendTxtKv(txt, "model=" + cfg.model);
    appendTxtKv(txt, "srcvers=" + cfg.srcVers);
    appendTxtKv(txt, "pi=e5f7a68d-6b0f-4f9e-9a4a-001122334455");
    return txt;
}

void appendRrHeader(std::vector<uint8_t>& out, const std::vector<std::string>& name, uint16_t type, uint16_t cls,
                    uint32_t ttl, const std::vector<uint8_t>& rdata) {
    pushDnsName(out, name);
    pushU16(out, type);
    pushU16(out, cls);
    pushU32(out, ttl);
    pushU16(out, static_cast<uint16_t>(rdata.size()));
    out.insert(out.end(), rdata.begin(), rdata.end());
}

std::string toLower(const std::string& s) {
    std::string out = s;
    for (size_t i = 0; i < out.size(); ++i) {
        out[i] = static_cast<char>(tolower(static_cast<unsigned char>(out[i])));
    }
    return out;
}

bool readDnsName(const uint8_t* pkt, size_t len, size_t& offset, std::string& outName) {
    outName.clear();
    size_t pos = offset;
    bool jumped = false;
    size_t jumpCount = 0;
    while (pos < len) {
        const uint8_t c = pkt[pos];
        if (c == 0) {
            if (!jumped) offset = pos + 1;
            return true;
        }
        if ((c & 0xC0) == 0xC0) {
            if (pos + 1 >= len) return false;
            const uint16_t ptr = static_cast<uint16_t>(((c & 0x3F) << 8) | pkt[pos + 1]);
            if (ptr >= len || ++jumpCount > 16) return false;
            if (!jumped) offset = pos + 2;
            pos = ptr;
            jumped = true;
            continue;
        }
        if ((c & 0xC0) != 0) return false;
        ++pos;
        if (pos + c > len) return false;
        if (!outName.empty()) outName.push_back('.');
        outName.append(reinterpret_cast<const char*>(pkt + pos), c);
        pos += c;
    }
    return false;
}

}  // namespace

std::vector<uint8_t> buildMdnsAnnouncement(const MdnsServiceConfig& cfg) {
    std::vector<std::string> servicesDnsSd;
    servicesDnsSd.push_back("_services");
    servicesDnsSd.push_back("_dns-sd");
    servicesDnsSd.push_back("_udp");
    servicesDnsSd.push_back("local");

    std::vector<std::string> airplayPtr;
    airplayPtr.push_back("_airplay");
    airplayPtr.push_back("_tcp");
    airplayPtr.push_back("local");

    std::vector<std::string> instanceName;
    instanceName.push_back(cfg.instanceName);
    instanceName.push_back("_airplay");
    instanceName.push_back("_tcp");
    instanceName.push_back("local");

    std::vector<std::string> hostName;
    hostName.push_back(cfg.hostLabel);
    hostName.push_back("local");

    const uint16_t anCount = cfg.hasIpv6 ? 6 : 5;
    std::vector<uint8_t> pkt;
    pkt.reserve(512);
    pushU16(pkt, 0);       // Transaction ID = 0 for mDNS
    pushU16(pkt, 0x8400);  // QR=1 (response), AA=1 (authoritative)
    pushU16(pkt, 0);       // QDCOUNT
    pushU16(pkt, anCount); // ANCOUNT
    pushU16(pkt, 0);       // NSCOUNT
    pushU16(pkt, 0);       // ARCOUNT

    // 1. PTR _services._dns-sd._udp.local. -> _airplay._tcp.local.
    {
        std::vector<uint8_t> rdata;
        pushDnsName(rdata, airplayPtr);
        appendRrHeader(pkt, servicesDnsSd, kTypePtr, kClassIn, 4500, rdata);
    }
    // 2. PTR _airplay._tcp.local. -> <instance>._airplay._tcp.local.
    {
        std::vector<uint8_t> rdata;
        pushDnsName(rdata, instanceName);
        appendRrHeader(pkt, airplayPtr, kTypePtr, kClassIn, 4500, rdata);
    }
    // 3. SRV <instance>._airplay._tcp.local. -> <host>.local.:port
    {
        std::vector<uint8_t> rdata;
        pushU16(rdata, 0);  // Priority
        pushU16(rdata, 0);  // Weight
        pushU16(rdata, cfg.port);
        pushDnsName(rdata, hostName);
        appendRrHeader(pkt, instanceName, kTypeSrv, kClassFlush, 120, rdata);
    }
    // 4. TXT <instance>._airplay._tcp.local.
    {
        const std::vector<uint8_t> rdata = buildTxtRecord(cfg);
        appendRrHeader(pkt, instanceName, kTypeTxt, kClassFlush, 4500, rdata);
    }
    // 5. A <host>.local. -> ipv4
    {
        std::vector<uint8_t> rdata(cfg.ipv4, cfg.ipv4 + 4);
        appendRrHeader(pkt, hostName, kTypeA, kClassFlush, 120, rdata);
    }
    // 6. Optional AAAA <host>.local. -> ipv6
    if (cfg.hasIpv6) {
        std::vector<uint8_t> rdata(cfg.ipv6, cfg.ipv6 + 16);
        appendRrHeader(pkt, hostName, kTypeAaaa, kClassFlush, 120, rdata);
    }
    return pkt;
}

bool handleMdnsQuery(const uint8_t* query, size_t len, const MdnsServiceConfig& cfg, std::vector<uint8_t>& outResp) {
    outResp.clear();
    if (!query || len < 12) return false;
    const uint16_t flags = static_cast<uint16_t>((static_cast<uint16_t>(query[2]) << 8) | query[3]);
    if ((flags & 0x8000) != 0) {
        return false;  // Not a query
    }
    const uint16_t qdCount = static_cast<uint16_t>((static_cast<uint16_t>(query[4]) << 8) | query[5]);
    if (qdCount == 0 || qdCount > 32) return false;

    const std::string targetAirplay = "_airplay._tcp.local";
    const std::string targetDnsSd = "_services._dns-sd._udp.local";
    const std::string targetInstance = toLower(cfg.instanceName) + "._airplay._tcp.local";
    const std::string targetHost = toLower(cfg.hostLabel) + ".local";

    size_t pos = 12;
    bool matched = false;
    for (uint16_t i = 0; i < qdCount; ++i) {
        std::string qname;
        if (!readDnsName(query, len, pos, qname)) return false;
        if (pos + 4 > len) return false;
        const uint16_t qtype = static_cast<uint16_t>((static_cast<uint16_t>(query[pos]) << 8) | query[pos + 1]);
        pos += 4;
        const std::string lname = toLower(qname);
        if (lname == targetAirplay && (qtype == kTypePtr || qtype == kTypeAny)) matched = true;
        else if (lname == targetDnsSd && (qtype == kTypePtr || qtype == kTypeAny)) matched = true;
        else if (lname == targetInstance && (qtype == kTypeSrv || qtype == kTypeTxt || qtype == kTypeAny)) matched = true;
        else if (lname == targetHost && (qtype == kTypeA || qtype == kTypeAaaa || qtype == kTypeAny)) matched = true;
    }
    if (!matched) return false;
    outResp = buildMdnsAnnouncement(cfg);
    return true;
}

}  // namespace cp
