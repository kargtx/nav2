// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Minimal mDNS responder (_airplay._tcp) + _carplay-ctrl._tcp browser + GET /ctrl-int/1/connect.
#include "cp_mdns.hpp"

#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <vector>

#include "evo_log.hpp"

namespace evo {

namespace {

void pushU16Be(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
}

void pushU32Be(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
}

void pushDnsName(std::vector<uint8_t>& out, const std::string& fqdn) {
    size_t start = 0;
    while (start < fqdn.size()) {
        size_t dot = fqdn.find('.', start);
        if (dot == std::string::npos) dot = fqdn.size();
        const size_t len = dot - start;
        if (len > 0 && len < 64) {
            out.push_back(static_cast<uint8_t>(len));
            out.insert(out.end(), fqdn.begin() + start, fqdn.begin() + dot);
        }
        start = dot + 1;
    }
    out.push_back(0);
}

void addTxtEntry(std::vector<uint8_t>& rdata, const std::string& kv) {
    if (kv.size() > 255) return;
    rdata.push_back(static_cast<uint8_t>(kv.size()));
    rdata.insert(rdata.end(), kv.begin(), kv.end());
}

void addRr(std::vector<uint8_t>& pkt, const std::string& name, uint16_t rtype, uint16_t rclass, uint32_t ttl,
           const std::vector<uint8_t>& rdata) {
    pushDnsName(pkt, name);
    pushU16Be(pkt, rtype);
    pushU16Be(pkt, rclass);
    pushU32Be(pkt, ttl);
    pushU16Be(pkt, static_cast<uint16_t>(rdata.size()));
    pkt.insert(pkt.end(), rdata.begin(), rdata.end());
}

bool getIfAddresses(const std::string& ifName, bool& hasV4, in_addr& v4Addr, bool& hasV6, in6_addr& v6Addr,
                    unsigned& ifIdx) {
    hasV4 = false;
    hasV6 = false;
    ifIdx = if_nametoindex(ifName.c_str());
    if (ifIdx == 0) return false;

    struct ifaddrs* ifa = nullptr;
    if (getifaddrs(&ifa) != 0) return false;
    for (struct ifaddrs* p = ifa; p; p = p->ifa_next) {
        if (!p->ifa_addr || !p->ifa_name || ifName != p->ifa_name) continue;
        if (p->ifa_addr->sa_family == AF_INET && !hasV4) {
            v4Addr = reinterpret_cast<sockaddr_in*>(p->ifa_addr)->sin_addr;
            hasV4 = true;
        } else if (p->ifa_addr->sa_family == AF_INET6 && !hasV6) {
            const in6_addr& a6 = reinterpret_cast<sockaddr_in6*>(p->ifa_addr)->sin6_addr;
            if (IN6_IS_ADDR_LINKLOCAL(&a6)) {
                v6Addr = a6;
                hasV6 = true;
            }
        }
    }
    freeifaddrs(ifa);
    return hasV4 || hasV6;
}

std::vector<uint8_t> buildAirplayAnnounce(uint16_t port, bool hasV4, const in_addr& v4, bool hasV6, const in6_addr& v6) {
    std::vector<uint8_t> pkt;
    // Header: ID=0, Flags=0x8400 (Response, Authoritative), QD=0, AN=4+(v4)+(v6), NS=0, AR=0
    const uint16_t anCount = 4 + (hasV4 ? 1 : 0) + (hasV6 ? 1 : 0);
    pushU16Be(pkt, 0);
    pushU16Be(pkt, 0x8400);
    pushU16Be(pkt, 0);
    pushU16Be(pkt, anCount);
    pushU16Be(pkt, 0);
    pushU16Be(pkt, 0);

    const std::string svcType = "_airplay._tcp.local";
    const std::string inst = "CarPlay._airplay._tcp.local";
    const std::string host = "cpentrynav.local";

    // 1. PTR _services._dns-sd._udp.local -> _airplay._tcp.local
    {
        std::vector<uint8_t> rd;
        pushDnsName(rd, svcType);
        addRr(pkt, "_services._dns-sd._udp.local", 12, 0x0001, 120, rd);
    }
    // 2. PTR _airplay._tcp.local -> CarPlay._airplay._tcp.local
    {
        std::vector<uint8_t> rd;
        pushDnsName(rd, inst);
        addRr(pkt, svcType, 12, 0x0001, 120, rd);
    }
    // 3. SRV CarPlay._airplay._tcp.local -> cpentrynav.local:port
    {
        std::vector<uint8_t> rd;
        pushU16Be(rd, 0);
        pushU16Be(rd, 0);
        pushU16Be(rd, port);
        pushDnsName(rd, host);
        addRr(pkt, inst, 33, 0x8001, 120, rd);
    }
    // 4. TXT CarPlay._airplay._tcp.local (genuine CarPlay features 0x44440B80,0x61 from rx_connect.rs)
    {
        std::vector<uint8_t> rd;
        addTxtEntry(rd, "deviceid=AA:BB:CC:DD:EE:01");
        addTxtEntry(rd, "features=0x44440B80,0x61");
        addTxtEntry(rd, "flags=0x4");
        addTxtEntry(rd, "model=BMW-EntryNav2");
        addTxtEntry(rd, "protovers=1.0");
        addTxtEntry(rd, "pi=dd52a0b0-5435-42ea-99dc-0a6b96bb433b");
        addTxtEntry(rd, "srcvers=320.17");
        addRr(pkt, inst, 16, 0x8001, 120, rd);
    }
    if (hasV4) {
        std::vector<uint8_t> rd(reinterpret_cast<const uint8_t*>(&v4), reinterpret_cast<const uint8_t*>(&v4) + 4);
        addRr(pkt, host, 1, 0x8001, 120, rd);
    }
    if (hasV6) {
        std::vector<uint8_t> rd(reinterpret_cast<const uint8_t*>(&v6), reinterpret_cast<const uint8_t*>(&v6) + 16);
        addRr(pkt, host, 28, 0x8001, 120, rd);
    }
    return pkt;
}

std::vector<uint8_t> buildCarplayCtrlQuery() {
    std::vector<uint8_t> pkt;
    pushU16Be(pkt, 0);
    pushU16Be(pkt, 0x0000);
    pushU16Be(pkt, 1);
    pushU16Be(pkt, 0);
    pushU16Be(pkt, 0);
    pushU16Be(pkt, 0);
    pushDnsName(pkt, "_carplay-ctrl._tcp.local");
    pushU16Be(pkt, 12);  // PTR
    pushU16Be(pkt, 1);   // IN
    return pkt;
}

bool skipDnsName(const uint8_t* pkt, size_t len, size_t& pos, std::string* outName = nullptr) {
    size_t cur = pos;
    bool jumped = false;
    size_t endPos = 0;
    int guard = 0;
    while (cur < len && guard++ < 64) {
        const uint8_t b = pkt[cur];
        if (b == 0) {
            if (!jumped) endPos = cur + 1;
            pos = endPos;
            return true;
        }
        if ((b & 0xC0) == 0xC0) {
            if (cur + 1 >= len) return false;
            if (!jumped) endPos = cur + 2;
            cur = static_cast<size_t>(((b & 0x3F) << 8) | pkt[cur + 1]);
            jumped = true;
            continue;
        }
        if (cur + 1 + b > len) return false;
        if (outName) {
            if (!outName->empty()) outName->push_back('.');
            outName->append(reinterpret_cast<const char*>(pkt + cur + 1), b);
        }
        cur += 1 + b;
    }
    return false;
}

bool dialCarplayCtrl(const sockaddr* sa, socklen_t salen) {
    const int fd = socket(sa->sa_family, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;
    struct timeval tv;
    tv.tv_sec = 2;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    if (connect(fd, sa, salen) != 0) {
        close(fd);
        return false;
    }
    const char req[] =
        "GET /ctrl-int/1/connect HTTP/1.1\r\n"
        "Host: carplay\r\n"
        "User-Agent: AirPlay/320.17\r\n"
        "AirPlay-Receiver-Device-ID: 187723572702721\r\n"
        "Connection: keep-alive\r\n\r\n";
    const ssize_t wr = send(fd, req, sizeof(req) - 1, 0);
    char resp[256];
    const ssize_t rd = (wr > 0) ? recv(fd, resp, sizeof(resp) - 1, 0) : -1;
    if (rd > 0) {
        resp[rd] = 0;
        ELOG("mDNS", "connect-out GET /ctrl-int/1/connect OK (%dB)", static_cast<int>(rd));
    }
    close(fd);
    return wr > 0;
}

void parseAndDialMdns(const uint8_t* pkt, size_t len, unsigned ifIdx, uint32_t& lastDialSec) {
    if (len < 12) return;
    const uint16_t flags = static_cast<uint16_t>((pkt[2] << 8) | pkt[3]);
    if ((flags & 0x8000) == 0) return;  // not a response

    const uint16_t qd = static_cast<uint16_t>((pkt[4] << 8) | pkt[5]);
    const uint16_t an = static_cast<uint16_t>((pkt[6] << 8) | pkt[7]);
    const uint16_t ns = static_cast<uint16_t>((pkt[8] << 8) | pkt[9]);
    const uint16_t ar = static_cast<uint16_t>((pkt[10] << 8) | pkt[11]);

    size_t pos = 12;
    for (uint16_t i = 0; i < qd; ++i) {
        if (!skipDnsName(pkt, len, pos) || pos + 4 > len) return;
        pos += 4;
    }

    bool sawCtrl = false;
    uint16_t srvPort = 0;
    std::vector<in6_addr> v6s;
    std::vector<in_addr> v4s;

    const uint32_t totalRr = static_cast<uint32_t>(an) + ns + ar;
    for (uint32_t i = 0; i < totalRr && pos < len; ++i) {
        std::string rname;
        if (!skipDnsName(pkt, len, pos, &rname) || pos + 10 > len) break;
        const uint16_t rtype = static_cast<uint16_t>((pkt[pos] << 8) | pkt[pos + 1]);
        const uint16_t rdlen = static_cast<uint16_t>((pkt[pos + 8] << 8) | pkt[pos + 9]);
        pos += 10;
        if (pos + rdlen > len) break;

        if (rname.find("_carplay-ctrl") != std::string::npos) {
            sawCtrl = true;
            if (rtype == 33 && rdlen >= 6) {
                srvPort = static_cast<uint16_t>((pkt[pos + 4] << 8) | pkt[pos + 5]);
            }
        } else if (rtype == 28 && rdlen == 16) {
            in6_addr a6;
            memcpy(&a6, pkt + pos, 16);
            if (IN6_IS_ADDR_LINKLOCAL(&a6)) v6s.push_back(a6);
        } else if (rtype == 1 && rdlen == 4) {
            in_addr a4;
            memcpy(&a4, pkt + pos, 4);
            v4s.push_back(a4);
        }
        pos += rdlen;
    }

    if (!sawCtrl || srvPort == 0) return;
    const uint32_t nowSec = static_cast<uint32_t>(monoMs() / 1000u);
    if (lastDialSec != 0 && nowSec - lastDialSec < 15) return;

    for (size_t i = 0; i < v6s.size(); ++i) {
        sockaddr_in6 sa6;
        memset(&sa6, 0, sizeof(sa6));
        sa6.sin6_family = AF_INET6;
        sa6.sin6_port = htons(srvPort);
        sa6.sin6_addr = v6s[i];
        sa6.sin6_scope_id = ifIdx;
        if (dialCarplayCtrl(reinterpret_cast<sockaddr*>(&sa6), sizeof(sa6))) {
            lastDialSec = nowSec ? nowSec : 1;
            return;
        }
    }
    for (size_t i = 0; i < v4s.size(); ++i) {
        sockaddr_in sa4;
        memset(&sa4, 0, sizeof(sa4));
        sa4.sin_family = AF_INET;
        sa4.sin_port = htons(srvPort);
        sa4.sin_addr = v4s[i];
        if (dialCarplayCtrl(reinterpret_cast<sockaddr*>(&sa4), sizeof(sa4))) {
            lastDialSec = nowSec ? nowSec : 1;
            return;
        }
    }
}

}  // namespace

CpMdnsDiscovery::CpMdnsDiscovery() : rtspPort_(5000), running_(false), started_(false) {}

CpMdnsDiscovery::~CpMdnsDiscovery() {
    stop();
}

bool CpMdnsDiscovery::start(const std::string& ifName, uint16_t rtspPort) {
    stop();
    ifName_ = ifName;
    rtspPort_ = rtspPort;
    running_.store(true);
    if (pthread_create(&thread_, nullptr, &CpMdnsDiscovery::threadStub, this) != 0) {
        running_.store(false);
        return false;
    }
    started_ = true;
    return true;
}

void CpMdnsDiscovery::stop() {
    running_.store(false);
    if (started_) {
        pthread_join(thread_, nullptr);
        started_ = false;
    }
}

void* CpMdnsDiscovery::threadStub(void* user) {
    static_cast<CpMdnsDiscovery*>(user)->loop();
    return nullptr;
}

void CpMdnsDiscovery::loop() {
    const int s4 = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (s4 >= 0) {
        const int on = 1;
        setsockopt(s4, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
        sockaddr_in bind4;
        memset(&bind4, 0, sizeof(bind4));
        bind4.sin_family = AF_INET;
        bind4.sin_port = htons(5353);
        bind4.sin_addr.s_addr = INADDR_ANY;
        bind(s4, reinterpret_cast<sockaddr*>(&bind4), sizeof(bind4));
    }

    const int s6 = socket(AF_INET6, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (s6 >= 0) {
        const int on = 1;
        setsockopt(s6, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
        setsockopt(s6, IPPROTO_IPV6, IPV6_V6ONLY, &on, sizeof(on));
        sockaddr_in6 bind6;
        memset(&bind6, 0, sizeof(bind6));
        bind6.sin6_family = AF_INET6;
        bind6.sin6_port = htons(5353);
        bind6.sin6_addr = in6addr_any;
        bind(s6, reinterpret_cast<sockaddr*>(&bind6), sizeof(bind6));
    }

    bool joined4 = false, joined6 = false;
    uint32_t lastAnnounceMs = 0;
    uint32_t lastDialSec = 0;
    uint8_t rx[2048];

    while (running_.load()) {
        bool hasV4 = false, hasV6 = false;
        in_addr v4;
        in6_addr v6;
        unsigned ifIdx = 0;
        if (getIfAddresses(ifName_, hasV4, v4, hasV6, v6, ifIdx)) {
            if (s4 >= 0 && hasV4 && !joined4) {
                ip_mreqn mreq;
                memset(&mreq, 0, sizeof(mreq));
                inet_pton(AF_INET, "224.0.0.251", &mreq.imr_multiaddr);
                mreq.imr_ifindex = static_cast<int>(ifIdx);
                setsockopt(s4, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq));
                setsockopt(s4, IPPROTO_IP, IP_MULTICAST_IF, &v4, sizeof(v4));
                joined4 = true;
            }
            if (s6 >= 0 && !joined6) {
                ipv6_mreq mreq6;
                memset(&mreq6, 0, sizeof(mreq6));
                inet_pton(AF_INET6, "ff02::fb", &mreq6.ipv6mr_multiaddr);
                mreq6.ipv6mr_interface = ifIdx;
                setsockopt(s6, IPPROTO_IPV6, IPV6_JOIN_GROUP, &mreq6, sizeof(mreq6));
                setsockopt(s6, IPPROTO_IPV6, IPV6_MULTICAST_IF, &ifIdx, sizeof(ifIdx));
                joined6 = true;
            }

            const uint32_t nowMs = monoMs();
            if (lastAnnounceMs == 0 || nowMs - lastAnnounceMs >= 1500) {
                lastAnnounceMs = nowMs;
                const std::vector<uint8_t> ann = buildAirplayAnnounce(rtspPort_, hasV4, v4, hasV6, v6);
                const std::vector<uint8_t> qry = buildCarplayCtrlQuery();

                if (s4 >= 0 && hasV4) {
                    sockaddr_in dst4;
                    memset(&dst4, 0, sizeof(dst4));
                    dst4.sin_family = AF_INET;
                    dst4.sin_port = htons(5353);
                    inet_pton(AF_INET, "224.0.0.251", &dst4.sin_addr);
                    sendto(s4, &ann[0], ann.size(), 0, reinterpret_cast<sockaddr*>(&dst4), sizeof(dst4));
                    sendto(s4, &qry[0], qry.size(), 0, reinterpret_cast<sockaddr*>(&dst4), sizeof(dst4));
                }
                if (s6 >= 0 && hasV6) {
                    sockaddr_in6 dst6;
                    memset(&dst6, 0, sizeof(dst6));
                    dst6.sin6_family = AF_INET6;
                    dst6.sin6_port = htons(5353);
                    dst6.sin6_scope_id = ifIdx;
                    inet_pton(AF_INET6, "ff02::fb", &dst6.sin6_addr);
                    sendto(s6, &ann[0], ann.size(), 0, reinterpret_cast<sockaddr*>(&dst6), sizeof(dst6));
                    sendto(s6, &qry[0], qry.size(), 0, reinterpret_cast<sockaddr*>(&dst6), sizeof(dst6));
                }
            }
        }

        struct pollfd pfds[2];
        int nfds = 0;
        if (s4 >= 0) pfds[nfds++] = {s4, POLLIN, 0};
        if (s6 >= 0) pfds[nfds++] = {s6, POLLIN, 0};
        if (nfds > 0 && poll(pfds, static_cast<nfds_t>(nfds), 200) > 0) {
            for (int i = 0; i < nfds; ++i) {
                if (!(pfds[i].revents & POLLIN)) continue;
                const ssize_t n = recv(pfds[i].fd, rx, sizeof(rx), 0);
                if (n > 0 && ifIdx != 0) {
                    parseAndDialMdns(rx, static_cast<size_t>(n), ifIdx, lastDialSec);
                }
            }
        } else if (nfds == 0) {
            usleep(200000);
        }
    }

    if (s4 >= 0) close(s4);
    if (s6 >= 0) close(s6);
}

}  // namespace evo
