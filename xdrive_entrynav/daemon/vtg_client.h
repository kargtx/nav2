#pragma once

#include "uds_transport.h"
#include <string>

namespace xdrive {

enum class AwdState {
    Unknown,
    AwdEnabled,   // 4WD (Stock)
    RwdOnly       // 100% RWD (xDrive Disabled)
};

struct VtgOperationResult {
    bool success;
    AwdState state;
    std::string message;
    uint8_t nrc;
};

class VtgClient {
public:
    VtgClient(const std::string& gatewayIp = "", int port = 6801);
    ~VtgClient();

    // High level operations
    VtgOperationResult queryStatus();
    VtgOperationResult disableAwd(); // Switches G-series to 100% RWD
    VtgOperationResult enableAwd();  // Restores G-series to Stock AWD

    void setGatewayIp(const std::string& ip) { m_transport.setHost(ip); }
    const std::string& getGatewayIp() const { return m_transport.getHost(); }

private:
    EnetTransport m_transport;

    bool ensureConnected();
    VtgOperationResult writeXdriveDid(uint8_t value);
};

} // namespace xdrive
