#include "uds_transport.h"

#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <cstring>
#include <iostream>
#include <fstream>
#include <chrono>

namespace xdrive {

static std::string nrcToString(uint8_t nrc) {
    switch (nrc) {
        case 0x10: return "GeneralReject";
        case 0x11: return "ServiceNotSupported";
        case 0x12: return "SubFunctionNotSupported";
        case 0x13: return "IncorrectMessageLengthOrInvalidFormat";
        case 0x22: return "ConditionsNotCorrect (Ensure Diagnostic Mode 3x Start, Engine OFF for G-Series!)";
        case 0x31: return "RequestOutOfRange";
        case 0x33: return "SecurityAccessDenied";
        case 0x78: return "ResponsePending";
        case 0x7F: return "ServiceNotSupportedInActiveSession";
        default: {
            char buf[32];
            snprintf(buf, sizeof(buf), "NRC 0x%02X", nrc);
            return std::string(buf);
        }
    }
}

std::string EnetTransport::detectGatewayIp() {
    // 1. Check user override in config file
    const char* configPaths[] = {
        "/var/opt/hmi/data/ID5/gateway-ip.txt",
        "/var/local/data/xdrive/gateway-ip.txt",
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

    // 2. Check /proc/net/route for default gateway
    std::ifstream routeFile("/proc/net/route");
    if (routeFile.is_open()) {
        std::string line;
        std::getline(routeFile, line); // Skip header
        while (std::getline(routeFile, line)) {
            char iface[32];
            unsigned long dest, gateway, flags;
            if (sscanf(line.c_str(), "%31s %lx %lx %lx", iface, &dest, &gateway, &flags) >= 3) {
                if (dest == 0 && gateway != 0) { // Default gateway
                    struct in_addr addr;
                    addr.s_addr = gateway;
                    return std::string(inet_ntoa(addr));
                }
            }
        }
    }

    // 3. BMW Default Central Gateway on Automotive Ethernet (BDC / ZGW)
    return "169.254.21.3";
}

EnetTransport::EnetTransport(const std::string& host, int port, int timeoutMs)
    : m_host(host), m_port(port), m_timeoutMs(timeoutMs), m_sockfd(-1) {}

EnetTransport::~EnetTransport() {
    disconnect();
}

bool EnetTransport::connect() {
    disconnect();

    m_sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if (m_sockfd < 0) {
        return false;
    }

    // Set non-blocking for connect with timeout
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

    int res = ::connect(m_sockfd, (struct sockaddr*)&serv_addr, sizeof(serv_addr));
    if (res < 0 && errno != EINPROGRESS) {
        disconnect();
        return false;
    }

    struct pollfd pfd;
    pfd.fd = m_sockfd;
    pfd.events = POLLOUT;
    int pollRes = poll(&pfd, 1, m_timeoutMs);
    if (pollRes <= 0) {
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

    // Restore blocking
    fcntl(m_sockfd, F_SETFL, flags);

    // Disable Nagle's algorithm for low-latency diagnostic packets
    int nodelay = 1;
    setsockopt(m_sockfd, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));

    return true;
}

void EnetTransport::disconnect() {
    if (m_sockfd >= 0) {
        close(m_sockfd);
        m_sockfd = -1;
    }
}

bool EnetTransport::isConnected() const {
    return m_sockfd >= 0;
}

bool EnetTransport::sendFrame(uint16_t msgType, const std::vector<uint8_t>& payload) {
    if (m_sockfd < 0) return false;

    uint32_t length = static_cast<uint32_t>(payload.size());
    uint8_t header[6];
    // Big Endian length (4 bytes) and msgType (2 bytes)
    header[0] = static_cast<uint8_t>((length >> 24) & 0xFF);
    header[1] = static_cast<uint8_t>((length >> 16) & 0xFF);
    header[2] = static_cast<uint8_t>((length >> 8) & 0xFF);
    header[3] = static_cast<uint8_t>(length & 0xFF);
    header[4] = static_cast<uint8_t>((msgType >> 8) & 0xFF);
    header[5] = static_cast<uint8_t>(msgType & 0xFF);

    std::vector<uint8_t> buffer;
    buffer.reserve(6 + payload.size());
    buffer.insert(buffer.end(), header, header + 6);
    buffer.insert(buffer.end(), payload.begin(), payload.end());

    size_t totalSent = 0;
    while (totalSent < buffer.size()) {
        ssize_t sent = ::send(m_sockfd, buffer.data() + totalSent, buffer.size() - totalSent, 0);
        if (sent <= 0) return false;
        totalSent += sent;
    }

    return true;
}

bool EnetTransport::recvExact(uint8_t* buffer, size_t length, int timeoutMs) {
    if (m_sockfd < 0) return false;

    size_t totalReceived = 0;
    auto start = std::chrono::steady_clock::now();

    while (totalReceived < length) {
        int elapsedMs = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count());
        int remainingMs = timeoutMs - elapsedMs;
        if (remainingMs <= 0) return false;

        struct pollfd pfd;
        pfd.fd = m_sockfd;
        pfd.events = POLLIN;
        int pollRes = poll(&pfd, 1, remainingMs);
        if (pollRes <= 0) return false;

        ssize_t r = ::recv(m_sockfd, buffer + totalReceived, length - totalReceived, 0);
        if (r <= 0) return false;
        totalReceived += r;
    }

    return true;
}

bool EnetTransport::sendUds(uint8_t targetAddr, uint8_t sourceAddr, const std::vector<uint8_t>& udsPayload) {
    std::vector<uint8_t> framePayload;
    framePayload.reserve(2 + udsPayload.size());
    framePayload.push_back(sourceAddr);
    framePayload.push_back(targetAddr);
    framePayload.insert(framePayload.end(), udsPayload.begin(), udsPayload.end());

    return sendFrame(ENET_TYPE_DIAG_MSG, framePayload);
}

UdsResult EnetTransport::recvUdsResponse(uint8_t expectedSid, int timeoutMs) {
    UdsResult result;
    result.success = false;
    result.sid = 0;
    result.nrc = 0;

    auto start = std::chrono::steady_clock::now();

    while (true) {
        int elapsedMs = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count());
        int remainingMs = timeoutMs - elapsedMs;
        if (remainingMs <= 0) {
            result.errorMessage = "Timeout waiting for diagnostic response";
            return result;
        }

        uint8_t header[6];
        if (!recvExact(header, 6, remainingMs)) {
            result.errorMessage = "Failed to receive ENET frame header";
            return result;
        }

        uint32_t length = (static_cast<uint32_t>(header[0]) << 24) |
                          (static_cast<uint32_t>(header[1]) << 16) |
                          (static_cast<uint32_t>(header[2]) << 8)  |
                          static_cast<uint32_t>(header[3]);
        uint16_t msgType = (static_cast<uint16_t>(header[4]) << 8) | static_cast<uint16_t>(header[5]);

        std::vector<uint8_t> payload(length);
        if (length > 0) {
            if (!recvExact(payload.data(), length, remainingMs)) {
                result.errorMessage = "Failed to receive ENET frame payload";
                return result;
            }
        }

        if (msgType == ENET_TYPE_ACK) {
            // Echo / ACK frame from gateway, continue waiting for diagnostic response
            continue;
        }

        if (msgType == ENET_TYPE_DIAG_MSG && payload.size() >= 3) {
            // payload[0] = source, payload[1] = destination
            // payload[2...] = UDS response
            uint8_t respSid = payload[2];
            result.sid = respSid;

            // Handle UDS Negative Response (0x7F)
            if (respSid == UDS_SID_NEGATIVE_RESP) {
                uint8_t requestedSid = payload.size() > 3 ? payload[3] : 0;
                uint8_t nrc = payload.size() > 4 ? payload[4] : 0;
                result.nrc = nrc;

                if (nrc == 0x78) {
                    // Response Pending (Wait for complete response)
                    continue;
                }

                result.success = false;
                result.errorMessage = nrcToString(nrc);
                return result;
            }

            // Check if response matches expected SID (positive response = expectedSid + 0x40)
            uint8_t expectedPos = expectedSid + 0x40;
            if (respSid == expectedPos || respSid == expectedSid) {
                result.success = true;
                result.data.assign(payload.begin() + 3, payload.end());
                return result;
            }
        }
    }
}

} // namespace xdrive
