#pragma once

#include <cstdint>
#include <vector>
#include <string>
#include <stdexcept>

namespace xdrive {

constexpr uint16_t ENET_TYPE_DIAG_MSG = 0x0001;
constexpr uint16_t ENET_TYPE_ACK      = 0x0002;

constexpr uint8_t ADDR_TESTER = 0xF4;
constexpr uint8_t ADDR_HU     = 0x63;
constexpr uint8_t ADDR_VTG    = 0x29; // Verteilergetriebe (Transfer Box ECU)
constexpr uint8_t ADDR_GW     = 0x10; // Central Gateway / BDC

constexpr uint8_t UDS_SID_DIAG_SESSION_CTRL = 0x10;
constexpr uint8_t UDS_SID_ECU_RESET         = 0x11;
constexpr uint8_t UDS_SID_READ_DATA_BY_ID   = 0x22;
constexpr uint8_t UDS_SID_WRITE_DATA_BY_ID  = 0x2E;
constexpr uint8_t UDS_SID_NEGATIVE_RESP     = 0x7F;

constexpr uint16_t DID_XDRIVE_MODE          = 0xDBE1;

constexpr uint8_t XDRIVE_MODE_DISABLE       = 0x00; // 100% Rear-Wheel Drive
constexpr uint8_t XDRIVE_MODE_ENABLE        = 0x01; // All-Wheel Drive (Stock)

struct UdsResult {
    bool success;
    uint8_t sid;
    uint8_t nrc; // Negative Response Code if !success
    std::vector<uint8_t> data;
    std::string errorMessage;
};

class EnetTransport {
public:
    EnetTransport(const std::string& host = "169.254.21.3", int port = 6801, int timeoutMs = 4000);
    ~EnetTransport();

    bool connect();
    void disconnect();
    bool isConnected() const;

    bool sendUds(uint8_t targetAddr, uint8_t sourceAddr, const std::vector<uint8_t>& udsPayload);
    UdsResult recvUdsResponse(uint8_t expectedSid, int timeoutMs = 4000);

    void setHost(const std::string& host) { m_host = host; }
    void setPort(int port) { m_port = port; }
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

} // namespace xdrive
