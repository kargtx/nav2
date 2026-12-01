#include "vtg_client.h"
#include <iostream>

namespace xdrive {

VtgClient::VtgClient(const std::string& gatewayIp, int port)
    : m_transport(gatewayIp.empty() ? EnetTransport::detectGatewayIp() : gatewayIp, port) {}

VtgClient::~VtgClient() {
    m_transport.disconnect();
}

bool VtgClient::ensureConnected() {
    if (m_transport.isConnected()) return true;
    return m_transport.connect();
}

VtgOperationResult VtgClient::queryStatus() {
    VtgOperationResult res;
    res.success = false;
    res.state = AwdState::Unknown;
    res.nrc = 0;

    if (!ensureConnected()) {
        res.message = "Не удалось подключиться к шлюзу BMW (" + m_transport.getHost() + ":" + std::to_string(m_transport.getPort()) + ")";
        return res;
    }

    // UDS ReadDataByIdentifier: Service 0x22, DID 0xDBE1
    std::vector<uint8_t> req = {
        UDS_SID_READ_DATA_BY_ID,
        static_cast<uint8_t>((DID_XDRIVE_MODE >> 8) & 0xFF),
        static_cast<uint8_t>(DID_XDRIVE_MODE & 0xFF)
    };

    if (!m_transport.sendUds(ADDR_VTG, ADDR_TESTER, req)) {
        res.message = "Ошибка отправки запроса в VTG (раздаточная коробка)";
        return res;
    }

    UdsResult udsResp = m_transport.recvUdsResponse(UDS_SID_READ_DATA_BY_ID, 3000);
    if (!udsResp.success) {
        res.nrc = udsResp.nrc;
        res.message = "VTG отклонил чтение: " + udsResp.errorMessage;
        return res;
    }

    // Expected response format: DID_HI, DID_LO, VALUE
    if (udsResp.data.size() >= 3 && udsResp.data[0] == 0xDB && udsResp.data[1] == 0xE1) {
        uint8_t mode = udsResp.data[2];
        res.success = true;
        if (mode == XDRIVE_MODE_DISABLE) {
            res.state = AwdState::RwdOnly;
            res.message = "Полный привод отключен (100% RWD режим активен)";
        } else if (mode == XDRIVE_MODE_ENABLE) {
            res.state = AwdState::AwdEnabled;
            res.message = "Полный привод включен (AWD стоковый режим активен)";
        } else {
            res.state = AwdState::Unknown;
            res.message = "Неизвестный статус VTG: 0x" + std::to_string(mode);
        }
        return res;
    }

    res.message = "Некорректный формат ответа от VTG";
    return res;
}

VtgOperationResult VtgClient::writeXdriveDid(uint8_t value) {
    VtgOperationResult res;
    res.success = false;
    res.state = AwdState::Unknown;
    res.nrc = 0;

    if (!ensureConnected()) {
        res.message = "Не удалось подключиться к шлюзу BMW (" + m_transport.getHost() + ":" + std::to_string(m_transport.getPort()) + ")";
        return res;
    }

    // UDS WriteDataByIdentifier: Service 0x2E, DID 0xDBE1, Value (0x00 or 0x01)
    std::vector<uint8_t> req = {
        UDS_SID_WRITE_DATA_BY_ID,
        static_cast<uint8_t>((DID_XDRIVE_MODE >> 8) & 0xFF),
        static_cast<uint8_t>(DID_XDRIVE_MODE & 0xFF),
        value
    };

    if (!m_transport.sendUds(ADDR_VTG, ADDR_TESTER, req)) {
        res.message = "Ошибка отправки команды записи в блок VTG";
        return res;
    }

    UdsResult udsResp = m_transport.recvUdsResponse(UDS_SID_WRITE_DATA_BY_ID, 4000);
    if (!udsResp.success) {
        res.nrc = udsResp.nrc;
        if (udsResp.nrc == 0x22) {
            res.message = "Ошибка NRC 0x22 (ConditionsNotCorrect): для G кузова заглушите двигатель и переведите авто в режим диагностики (нажмите кнопку START 3 раза подряд без педали тормоза)!";
        } else {
            res.message = "VTG отклонил команду: " + udsResp.errorMessage;
        }
        return res;
    }

    // Positive Response: 6E DB E1
    if (udsResp.data.size() >= 2 && udsResp.data[0] == 0xDB && udsResp.data[1] == 0xE1) {
        res.success = true;
        res.state = (value == XDRIVE_MODE_DISABLE) ? AwdState::RwdOnly : AwdState::AwdEnabled;
        if (value == XDRIVE_MODE_DISABLE) {
            res.message = "УСПЕХ: Полный привод отключен! Автомобиль переведен в режим 100% RWD.";
        } else {
            res.message = "УСПЕХ: Полный привод включен! Автомобиль возвращен в заводской режим AWD.";
        }
        return res;
    }

    res.message = "Неожиданный формат положительного ответа от VTG";
    return res;
}

VtgOperationResult VtgClient::disableAwd() {
    return writeXdriveDid(XDRIVE_MODE_DISABLE);
}

VtgOperationResult VtgClient::enableAwd() {
    return writeXdriveDid(XDRIVE_MODE_ENABLE);
}

} // namespace xdrive
