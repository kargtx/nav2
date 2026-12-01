#pragma once

#include "uds_transport.hpp"
#include <string>
#include <vector>

namespace entrynav {

struct DtcEntry {
    uint32_t code = 0;   // 24-bit BMW DTC
    uint8_t status = 0;  // UDS status byte
    bool active = false;
    bool stored = false;
    std::string hexCode;
    std::string description;
};

struct FaultReadResult {
    bool success = false;
    uint8_t ecuAddr = ADDR_DME;
    std::string errorMessage;
    std::vector<DtcEntry> dtcs;
};

struct BoostLiveData {
    bool success = false;
    std::string errorMessage;
    double boostBar = 0.0;
    double boostPsi = 0.0;
    double mapKpa = 0.0;
    double baroKpa = 101.3;
    int rpm = 0;
    int oilTempC = 0;
    int coolantTempC = 0;
    int iatTempC = 0;
    double voltage = 0.0;
    int loadPct = 0;
    bool hasOilTemp = false;
};

class DiagClient {
public:
    explicit DiagClient(const std::string& gatewayIp = "", int port = 6801);

    FaultReadResult readFaults(uint8_t ecuAddr = ADDR_DME);
    bool clearFaults(uint8_t ecuAddr, std::string& outMessage);
    BoostLiveData readBoostLive();

    static std::string describeBmwDtc(uint32_t code);

private:
    EnetTransport m_transport;
    double m_lastBaroKpa = 101.3;
    bool m_baroRead = false;

    bool readObdPid(uint8_t ecuAddr, uint8_t pid, std::vector<uint8_t>& outBytes);
};

} // namespace entrynav
