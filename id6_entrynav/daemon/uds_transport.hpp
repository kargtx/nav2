#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace entrynav {

constexpr uint16_t ENET_TYPE_DIAG_MSG = 0x0001;
constexpr uint16_t ENET_TYPE_ACK      = 0x0002;

constexpr uint8_t ADDR_TESTER = 0xF4;
constexpr uint8_t ADDR_DME    = 0x12; // Engine (DME / DDE)
constexpr uint8_t ADDR_EGS    = 0x18; // Transmission (EGS)
constexpr uint8_t ADDR_VTG    = 0x29; // Transfer Box (VTG)
constexpr uint8_t ADDR_BDC    = 0x40; // Body Domain Controller / FEM
constexpr uint8_t ADDR_GW     = 0x10; // Central Gateway (ZGW)

constexpr uint8_t UDS_SID_DIAG_SESSION_CTRL = 0x10;
constexpr uint8_t UDS_SID_CLEAR_DTC         = 0x14;
constexpr uint8_t UDS_SID_READ_DTC_INFO     = 0x19;
constexpr uint8_t UDS_SID_READ_DATA_BY_ID   = 0x22;
constexpr uint8_t UDS_SID_NEGATIVE_RESP     = 0x7F;

struct UdsResult {
    bool success = false;
    uint8_t sid = 0;
    uint8_t nrc = 0;
    std::vector<uint8_t> data;
    std::string errorMessage;
};

class EnetTransport {
public:
    EnetTransport(const std::string& host = "", int port = 6801, int timeoutMs = 2500);
    ~EnetTransport();

    bool connect();
    void disconnect();
    bool isConnected() const { return m_sockfd >= 0; }

    bool sendUds(uint8_t targetAddr, uint8_t sourceAddr, const std::vector<uint8_t>& udsPayload);
    UdsResult recvUdsResponse(uint8_t expectedSid, int timeoutMs = 2500);

    // Convenience helper: sends request and handles 0x78 ResponsePending automatically
    UdsResult transceive(uint8_t targetAddr, const std::vector<uint8_t>& udsPayload, int timeoutMs = 2500);

    void setHost(const std::string& host) { m_host = host; }
    const std::string& getHost() const { return m_host; }
    int getPort() const { return m_port; }

    static std::string detectGatewayIp();

private:
    std::string m_host;
    int m_port;
    int m_timeoutMs;
    int m_sockfd;

    bool sendFrame(uint16_t msgType, const std::vector<uint8_t>& payload);
    bool recvExact(uint8_t* buffer, size_t length, int timeoutMs);
};

} // namespace entrynav
