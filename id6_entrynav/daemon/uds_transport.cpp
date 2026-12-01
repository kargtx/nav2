#include "uds_transport.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

namespace entrynav {

static std::string nrcToString(uint8_t nrc) {
    switch (nrc) {
        case 0x10: return "GeneralReject";
        case 0x11: return "ServiceNotSupported";
        case 0x12: return "SubFunctionNotSupported";
        case 0x13: return "IncorrectLength";
        case 0x22: return "ConditionsNotCorrect";
        case 0x31: return "RequestOutOfRange";
        case 0x33: return "SecurityAccessDenied";
        case 0x78: return "ResponsePending";
        case 0x7F: return "ServiceNotSupportedInSession";
        default: {
            char buf[24];
            snprintf(buf, sizeof(buf), "NRC 0x%02X", nrc);
            return std::string(buf);
        }
    }
}

std::string EnetTransport::detectGatewayIp() {
    const char* configPaths[] = {
        "/var/opt/hmi/data/ID5/gateway-ip.txt",
        "/var/local/data/entrynav_apps/gateway-ip.txt",
        "/tmp/gateway-ip.txt"
    };
    for (const char* path : configPaths) {
        std::ifstream file(path);
        if (file.is_open()) {
            std::string ip;
            if (file >> ip && !ip.empty()) {
                return ip;
            }
        }
    }

    std::ifstream routeFile("/proc/net/route");
    if (routeFile.is_open()) {
        std::string line;
        std::getline(routeFile, line);
        while (std::getline(routeFile, line)) {
            char iface[32];
            unsigned long dest = 0, gateway = 0, flags = 0;
            if (sscanf(line.c_str(), "%31s %lx %lx %lx", iface, &dest, &gateway, &flags) >= 3) {
                if (dest == 0 && gateway != 0) {
                    struct in_addr addr;
                    addr.s_addr = static_cast<in_addr_t>(gateway);
                    return std::string(inet_ntoa(addr));
                }
            }
        }
    }

    return "169.254.21.3";
}

EnetTransport::EnetTransport(const std::string& host, int port, int timeoutMs)
    : m_host(host.empty() ? detectGatewayIp() : host),
      m_port(port),
      m_timeoutMs(timeoutMs),
      m_sockfd(-1) {}

EnetTransport::~EnetTransport() {
    disconnect();
}

void EnetTransport::disconnect() {
    if (m_sockfd >= 0) {
        close(m_sockfd);
        m_sockfd = -1;
    }
}

bool EnetTransport::connect() {
    disconnect();

    m_sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if (m_sockfd < 0) return false;

    int flags = fcntl(m_sockfd, F_GETFL, 0);
    fcntl(m_sockfd, F_SETFL, flags | O_NONBLOCK);

    struct sockaddr_in serv_addr;
    std::memset(&serv_addr, 0, sizeof(serv_addr));
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_port = htons(static_cast<uint16_t>(m_port));

    if (inet_pton(AF_INET, m_host.c_str(), &serv_addr.sin_addr) <= 0) {
        disconnect();
        return false;
    }

    int res = ::connect(m_sockfd, reinterpret_cast<struct sockaddr*>(&serv_addr), sizeof(serv_addr));
    if (res < 0 && errno != EINPROGRESS) {
        disconnect();
        return false;
    }

    struct pollfd pfd;
    pfd.fd = m_sockfd;
    pfd.events = POLLOUT;
    if (poll(&pfd, 1, m_timeoutMs) <= 0) {
        disconnect();
        return false;
    }

    int so_error = 0;
    socklen_t len = sizeof(so_error);
    getsockopt(m_sockfd, SOL_SOCKET, SO_ERROR, &so_error, &len);
    if (so_error != 0) {
        disconnect();
        return false;
    }

    fcntl(m_sockfd, F_SETFL, flags);
    int one = 1;
    setsockopt(m_sockfd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    return true;
}

bool EnetTransport::sendFrame(uint16_t msgType, const std::vector<uint8_t>& payload) {
    if (m_sockfd < 0) return false;

    uint32_t len = static_cast<uint32_t>(payload.size());
    std::vector<uint8_t> frame(6 + len);
    frame[0] = static_cast<uint8_t>((len >> 24) & 0xFF);
    frame[1] = static_cast<uint8_t>((len >> 16) & 0xFF);
    frame[2] = static_cast<uint8_t>((len >> 8) & 0xFF);
    frame[3] = static_cast<uint8_t>(len & 0xFF);
    frame[4] = static_cast<uint8_t>((msgType >> 8) & 0xFF);
    frame[5] = static_cast<uint8_t>(msgType & 0xFF);
    if (len > 0) {
        std::memcpy(&frame[6], payload.data(), len);
    }

    size_t sent = 0;
    while (sent < frame.size()) {
        ssize_t n = send(m_sockfd, frame.data() + sent, frame.size() - sent, MSG_NOSIGNAL);
        if (n <= 0) {
            if (errno == EINTR) continue;
            disconnect();
            return false;
        }
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool EnetTransport::recvExact(uint8_t* buffer, size_t length, int timeoutMs) {
    size_t received = 0;
    while (received < length) {
        struct pollfd pfd;
        pfd.fd = m_sockfd;
        pfd.events = POLLIN;
        int pr = poll(&pfd, 1, timeoutMs);
        if (pr <= 0) return false;

        ssize_t n = recv(m_sockfd, buffer + received, length - received, 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            disconnect();
            return false;
        }
        received += static_cast<size_t>(n);
    }
    return true;
}

bool EnetTransport::sendUds(uint8_t targetAddr, uint8_t sourceAddr, const std::vector<uint8_t>& udsPayload) {
    std::vector<uint8_t> payload(2 + udsPayload.size());
    payload[0] = sourceAddr;
    payload[1] = targetAddr;
    if (!udsPayload.empty()) {
        std::memcpy(&payload[2], udsPayload.data(), udsPayload.size());
    }
    return sendFrame(ENET_TYPE_DIAG_MSG, payload);
}

UdsResult EnetTransport::recvUdsResponse(uint8_t expectedSid, int timeoutMs) {
    UdsResult res;
    if (m_sockfd < 0) {
        res.errorMessage = "Socket not connected";
        return res;
    }

    for (int attempt = 0; attempt < 16; ++attempt) {
        uint8_t hdr[6];
        if (!recvExact(hdr, 6, timeoutMs)) {
            res.errorMessage = "Gateway timeout";
            return res;
        }

        uint32_t len = (static_cast<uint32_t>(hdr[0]) << 24) |
                       (static_cast<uint32_t>(hdr[1]) << 16) |
                       (static_cast<uint32_t>(hdr[2]) << 8) |
                       static_cast<uint32_t>(hdr[3]);
        uint16_t msgType = static_cast<uint16_t>((hdr[4] << 8) | hdr[5]);

        if (len > 65536) {
            disconnect();
            res.errorMessage = "Invalid HSFZ frame length";
            return res;
        }

        std::vector<uint8_t> payload(len);
        if (len > 0 && !recvExact(payload.data(), len, timeoutMs)) {
            res.errorMessage = "Truncated HSFZ frame";
            return res;
        }

        if (msgType == ENET_TYPE_ACK) {
            continue;
        }
        if (msgType != ENET_TYPE_DIAG_MSG || payload.size() < 3) {
            continue;
        }

        // payload[0] = src, payload[1] = dst, payload[2..] = UDS
        uint8_t respSid = payload[2];
        if (respSid == UDS_SID_NEGATIVE_RESP && payload.size() >= 5) {
            uint8_t reqSid = payload[3];
            uint8_t nrc = payload[4];
            if (reqSid == expectedSid && nrc == 0x78) {
                continue; // ResponsePending
            }
            res.sid = respSid;
            res.nrc = nrc;
            res.errorMessage = nrcToString(nrc);
            return res;
        }

        if (respSid == static_cast<uint8_t>(expectedSid + 0x40)) {
            res.success = true;
            res.sid = respSid;
            res.data.assign(payload.begin() + 3, payload.end());
            return res;
        }
    }

    res.errorMessage = "Too many unexpected frames";
    return res;
}

UdsResult EnetTransport::transceive(uint8_t targetAddr, const std::vector<uint8_t>& udsPayload, int timeoutMs) {
    UdsResult res;
    if (udsPayload.empty()) {
        res.errorMessage = "Empty UDS payload";
        return res;
    }
    if (!isConnected() && !connect()) {
        res.errorMessage = "Gateway unreachable (" + m_host + ")";
        return res;
    }
    if (!sendUds(targetAddr, ADDR_TESTER, udsPayload)) {
        // One reconnect retry
        if (!connect() || !sendUds(targetAddr, ADDR_TESTER, udsPayload)) {
            res.errorMessage = "Send failed";
            return res;
        }
    }
    return recvUdsResponse(udsPayload[0], timeoutMs);
}

} // namespace entrynav
