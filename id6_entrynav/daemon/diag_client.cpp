#include "diag_client.hpp"
#include <cstdio>
#include <cstring>

namespace entrynav {

DiagClient::DiagClient(const std::string& gatewayIp, int port)
    : m_transport(gatewayIp, port, 2500) {}

std::string DiagClient::describeBmwDtc(uint32_t code) {
    switch (code) {
        case 0x102001: return "Air mass plausibility (too high)";
        case 0x102002: return "Air mass plausibility (too low)";
        case 0x118001: return "Fuel-air mixture too lean";
        case 0x118002: return "Fuel-air mixture too rich";
        case 0x118401: return "Mixture control: too lean";
        case 0x11A002: return "Fuel high pressure: too low";
        case 0x120308: return "Charge air pressure too low (boost leak)";
        case 0x120408: return "Charge pressure control deactivated";
        case 0x123401: return "Wastegate valve electrical/short";
        case 0x123431: return "Wastegate valve position implausible";
        case 0x130308: return "VANOS exhaust: control fault";
        case 0x130F20: return "Exhaust camshaft: angle offset";
        case 0x140001: return "Misfire, multiple cylinders";
        case 0x140101: return "Misfire, cylinder 1";
        case 0x140201: return "Misfire, cylinder 2";
        case 0x140301: return "Misfire, cylinder 3";
        case 0x140401: return "Misfire, cylinder 4";
        case 0x140501: return "Misfire, cylinder 5";
        case 0x140601: return "Misfire, cylinder 6";
        case 0x152008: return "Superknocking: multiple cylinders";
        case 0x160001: return "Crankshaft sensor signal fault";
        case 0x1B5202: return "Terminal 15N wakeup line fault";
        case 0x1C2001: return "Engine oil pressure too low";
        case 0x1F0515: return "Valvetronic internal fault";
        case 0x20A001: return "Coolant pump: blocked / dry run";
        case 0x21A02D: return "Combustion: engine start aborted";
        case 0x244C00: return "Boost pressure below limit (DDE)";
        case 0x290900: return "Air mass system: measured too high (DDE)";
        case 0x420641: return "EGS: Gear ratio monitoring fault";
        case 0x4209A4: return "EGS: Transmission fluid temp high";
        case 0x440102: return "VTG: Transfer box oil wear";
        default:       return "BMW DTC";
    }
}

FaultReadResult DiagClient::readFaults(uint8_t ecuAddr) {
    FaultReadResult res;
    res.ecuAddr = ecuAddr;

    // 0x19 0x02 0x09 (reportDTCByStatusMask: testFailed | confirmedDTC)
    UdsResult u = m_transport.transceive(ecuAddr, {UDS_SID_READ_DTC_INFO, 0x02, 0x09}, 3000);
    if (!u.success) {
        // Fallback mask 0xFF (all DTCs)
        u = m_transport.transceive(ecuAddr, {UDS_SID_READ_DTC_INFO, 0x02, 0xFF}, 3000);
    }
    if (!u.success) {
        // Fallback: try ExtendedDiagnosticSession 0x10 0x03 then retry
        UdsResult sess = m_transport.transceive(ecuAddr, {UDS_SID_DIAG_SESSION_CTRL, 0x03}, 2000);
        if (sess.success) {
            u = m_transport.transceive(ecuAddr, {UDS_SID_READ_DTC_INFO, 0x02, 0x09}, 3000);
        }
    }

    if (!u.success) {
        res.errorMessage = u.errorMessage;
        return res;
    }

    // Response data after 0x59: [subfn=0x02, availMask, (dtcHi, dtcMid, dtcLo, status)*]
    if (u.data.size() < 2) {
        res.errorMessage = "Malformed 0x59 response";
        return res;
    }

    res.success = true;
    for (size_t i = 2; i + 3 < u.data.size(); i += 4) {
        uint32_t code = (static_cast<uint32_t>(u.data[i]) << 16) |
                        (static_cast<uint32_t>(u.data[i + 1]) << 8) |
                        static_cast<uint32_t>(u.data[i + 2]);
        uint8_t status = u.data[i + 3];

        // Ignore empty 0x000000
        if (code == 0) continue;

        DtcEntry e;
        e.code = code;
        e.status = status;
        e.active = (status & 0x01) != 0;
        e.stored = (status & 0x08) != 0;
        char buf[16];
        snprintf(buf, sizeof(buf), "%06X", code);
        e.hexCode = buf;
        e.description = describeBmwDtc(code);
        res.dtcs.push_back(e);
    }

    return res;
}

bool DiagClient::clearFaults(uint8_t ecuAddr, std::string& outMessage) {
    // 0x14 0xFF 0xFF 0xFF (ClearDiagnosticInformation: all groups)
    UdsResult u = m_transport.transceive(ecuAddr, {UDS_SID_CLEAR_DTC, 0xFF, 0xFF, 0xFF}, 4000);
    if (!u.success) {
        UdsResult sess = m_transport.transceive(ecuAddr, {UDS_SID_DIAG_SESSION_CTRL, 0x03}, 2000);
        if (sess.success) {
            u = m_transport.transceive(ecuAddr, {UDS_SID_CLEAR_DTC, 0xFF, 0xFF, 0xFF}, 4000);
        }
    }

    if (u.success) {
        outMessage = "Fault codes cleared";
        return true;
    }
    outMessage = u.errorMessage;
    return false;
}

bool DiagClient::readObdPid(uint8_t ecuAddr, uint8_t pid, std::vector<uint8_t>& outBytes) {
    // BMW DME/DDE supports OBD-II Mode 0x01 over HSFZ/UDS, and also UDS 0x22 0xF4 <PID>
    UdsResult u = m_transport.transceive(ecuAddr, {0x01, pid}, 1000);
    if (u.success && u.data.size() >= 2 && u.data[0] == pid) {
        outBytes.assign(u.data.begin() + 1, u.data.end());
        return true;
    }
    // Fallback: UDS ReadDataByIdentifier 0x22 0xF4 <PID> (standard ISO 14229 OBD-DID mapping)
    u = m_transport.transceive(ecuAddr, {UDS_SID_READ_DATA_BY_ID, 0xF4, pid}, 1000);
    if (u.success && u.data.size() >= 3 && u.data[0] == 0xF4 && u.data[1] == pid) {
        outBytes.assign(u.data.begin() + 2, u.data.end());
        return true;
    }
    return false;
}

BoostLiveData DiagClient::readBoostLive() {
    BoostLiveData out;
    std::vector<uint8_t> b;

    // 1. Barometric pressure (PID 0x33) once per session
    if (!m_baroRead) {
        if (readObdPid(ADDR_DME, 0x33, b) && !b.empty()) {
            m_lastBaroKpa = static_cast<double>(b[0]);
            m_baroRead = true;
        }
    }
    out.baroKpa = m_lastBaroKpa;

    // 2. Intake MAP (PID 0x0B)
    if (!readObdPid(ADDR_DME, 0x0B, b) || b.empty()) {
        out.errorMessage = "DME (0x12) unreachable or ignition OFF";
        return out;
    }
    out.success = true;
    out.mapKpa = static_cast<double>(b[0]);
    out.boostBar = (out.mapKpa - out.baroKpa) / 100.0;
    out.boostPsi = out.boostBar * 14.5038;

    // 3. RPM (PID 0x0C)
    if (readObdPid(ADDR_DME, 0x0C, b) && b.size() >= 2) {
        out.rpm = ((static_cast<int>(b[0]) << 8) | b[1]) / 4;
    }

    // 4. Coolant Temp (PID 0x05)
    if (readObdPid(ADDR_DME, 0x05, b) && !b.empty()) {
        out.coolantTempC = static_cast<int>(b[0]) - 40;
    }

    // 5. Intake Air Temp (PID 0x0F)
    if (readObdPid(ADDR_DME, 0x0F, b) && !b.empty()) {
        out.iatTempC = static_cast<int>(b[0]) - 40;
    }

    // 6. Oil Temp (PID 0x5C)
    if (readObdPid(ADDR_DME, 0x5C, b) && !b.empty()) {
        out.oilTempC = static_cast<int>(b[0]) - 40;
        out.hasOilTemp = true;
    }

    // 7. Control Module Voltage (PID 0x42)
    if (readObdPid(ADDR_DME, 0x42, b) && b.size() >= 2) {
        out.voltage = ((static_cast<int>(b[0]) << 8) | b[1]) / 1000.0;
    }

    // 8. Calculated Engine Load (PID 0x04)
    if (readObdPid(ADDR_DME, 0x04, b) && !b.empty()) {
        out.loadPct = (static_cast<int>(b[0]) * 100) / 255;
    }

    return out;
}

} // namespace entrynav
