package com.bmw.sshactivator

import android.net.Network
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket

class ActivationSession(
    private val host: String,
    private val port: Int = 6801,
    private val network: Network? = null,
    private val localAddress: InetAddress? = null,
    private val onProgress: (String, Float) -> Unit = { _, _ -> }
) {
    private val transport = EnetTransport(host, port, network = network, localAddress = localAddress)
    var vin: String = ""
        private set
    var shortVin: String = ""
        private set
    var firmware: String = ""
        private set
    var serial: String = ""
        private set
    var seed: ByteArray? = null
        private set

    private fun sendAndCheck(payload: ByteArray, expectedSid: Int, stepDesc: String): ByteArray {
        transport.sendUds(payload)
        val resp = transport.recvUdsResponse(expectedSid)
        val sid = resp[0].toInt() and 0xFF
        if (sid == 0x7F) {
            val nrc = if (resp.size > 2) resp[2].toInt() and 0xFF else 0
            throw IllegalStateException("$stepDesc rejected by ECU with NRC 0x${nrc.toString(16).uppercase()}")
        }
        return resp.copyOfRange(1, resp.size)
    }

    fun checkSshPort(timeoutMs: Int = 2500): Boolean {
        return try {
            val sock = if (network != null) {
                try {
                    network.socketFactory.createSocket()
                } catch (_: Exception) {
                    Socket().also { s -> try { network.bindSocket(s) } catch (_: Exception) {} }
                }
            } else {
                Socket().also { s ->
                    if (localAddress != null) {
                        try { s.bind(InetSocketAddress(localAddress, 0)) } catch (_: Exception) {}
                    }
                }
            }
            sock.use {
                it.connect(InetSocketAddress(host, 22), timeoutMs)
                true
            }
        } catch (_: Exception) {
            false
        }
    }

    private fun waitForReboot(timeoutMs: Long = 50000) {
        transport.close()
        Thread.sleep(2000)

        val start = System.currentTimeMillis()
        while (System.currentTimeMillis() - start < timeoutMs) {
            try {
                transport.connect()
                transport.sendUds(UdsProtocol.makeReadDid(UdsProtocol.DID_ACTIVE_SESSION))
                val raw = transport.recvUdsResponse(UdsProtocol.SID_READ_DATA_BY_ID, 2000)
                if ((raw[0].toInt() and 0xFF) == (UdsProtocol.SID_READ_DATA_BY_ID + 0x40)) {
                    return // ECU is back online!
                }
            } catch (_: Exception) {
                Thread.sleep(1500)
            }
        }
        throw IllegalStateException("ECU did not recover within ${timeoutMs / 1000}s after reboot")
    }

    fun runIdentification(): Map<String, String> {
        onProgress("Подключение к диагностическому порту $port...", 5f)
        transport.connect()

        onProgress("Чтение VIN (DID F190)...", 10f)
        var vinData = try {
            sendAndCheck(UdsProtocol.makeReadDid(UdsProtocol.DID_VIN), UdsProtocol.SID_READ_DATA_BY_ID, "Read VIN")
        } catch (e: Exception) {
            val msg = e.message ?: e.toString()
            if (msg.contains("timed out", ignoreCase = true) || msg.contains("Timeout", ignoreCase = true)) {
                throw IllegalStateException(
                    "Таймаут ответа UDS от ГУ (0x63) на порту $port. Проверьте зажигание/CAN wake-up, режим диагностики (3x Start) или то, что IP указывает на шлюз/ГУ."
                )
            }
            throw e
        }
        if (vinData.size >= 19 && (vinData[0].toInt() and 0xFF) == 0xF1 && (vinData[1].toInt() and 0xFF) == 0x90) {
            vinData = vinData.copyOfRange(2, vinData.size)
        }
        vin = String(vinData.take(17).toByteArray()).trim()

        onProgress("Чтение короткого VIN (DID 37FE)...", 13f)
        try {
            var svData = sendAndCheck(UdsProtocol.makeReadDid(UdsProtocol.DID_SHORT_VIN), UdsProtocol.SID_READ_DATA_BY_ID, "Read Short VIN")
            if (svData.size >= 2 && (svData[0].toInt() and 0xFF) == 0x37 && (svData[1].toInt() and 0xFF) == 0xFE) {
                svData = svData.copyOfRange(2, svData.size)
            }
            shortVin = String(svData).trim()
        } catch (_: Exception) {}

        onProgress("Чтение версии ПО (DID D03F)...", 16f)
        try {
            var fwData = sendAndCheck(UdsProtocol.makeReadDid(UdsProtocol.DID_FIRMWARE_STRING), UdsProtocol.SID_READ_DATA_BY_ID, "Read FW")
            if (fwData.size >= 2 && (fwData[0].toInt() and 0xFF) == 0xD0 && (fwData[1].toInt() and 0xFF) == 0x3F) {
                fwData = fwData.copyOfRange(2, fwData.size)
            }
            firmware = String(fwData).trim { it <= ' ' || it == '\u0001' }
        } catch (_: Exception) {}

        onProgress("Чтение серийного номера (DID F18C)...", 20f)
        try {
            var serData = sendAndCheck(UdsProtocol.makeReadDid(UdsProtocol.DID_SERIAL_NUM), UdsProtocol.SID_READ_DATA_BY_ID, "Read Serial")
            if (serData.size >= 2 && (serData[0].toInt() and 0xFF) == 0xF1 && (serData[1].toInt() and 0xFF) == 0x8C) {
                serData = serData.copyOfRange(2, serData.size)
            }
            serial = String(serData).trim()
        } catch (_: Exception) {}

        return mapOf("vin" to vin, "firmware" to firmware, "serial" to serial)
    }

    fun requestSeed(): ByteArray {
        onProgress("Запрос SecurityAccess Seed (Level 0x13)...", 30f)
        val seedData = sendAndCheck(UdsProtocol.makeSecuritySeedReq(), UdsProtocol.SID_SECURITY_ACCESS, "Request Seed")
        val s = if (seedData.isNotEmpty() && seedData[0].toInt() == 0x13) {
            seedData.copyOfRange(1, Math.min(9, seedData.size))
        } else {
            seedData.copyOfRange(0, Math.min(8, seedData.size))
        }
        this.seed = s
        return s
    }

    fun activateSsh(keyBlob: ByteArray? = null): Boolean {
        try {
            // Phase 1: Identify
            runIdentification()

            // Phase 2: Prepare (matches Wireshark feature_success.pcapng)
            onProgress("Очистка диагностических ошибок (ClearDTC 14 FF FF FF)...", 24f)
            try {
                sendAndCheck(UdsProtocol.makeClearDtc(), UdsProtocol.SID_CLEAR_DTC, "Clear DTC")
            } catch (_: Exception) {}

            onProgress("Подготовка хранилища (Routine 0x0F06)...", 27f)
            try {
                sendAndCheck(UdsProtocol.makeRoutineCtrl(0x01, UdsProtocol.ROUTINE_FEATURE_PREP), UdsProtocol.SID_ROUTINE_CTRL, "Prepare Activation")
            } catch (_: Exception) {}

            onProgress("Переход в Extended Session (10 03)...", 30f)
            try {
                sendAndCheck(UdsProtocol.makeDiagSessionCtrl(UdsProtocol.SESSION_EXTENDED), UdsProtocol.SID_DIAG_SESSION_CTRL, "Extended Session")
            } catch (_: Exception) {}

            onProgress("Переход в инженерную сессию Feature (10 42)...", 33f)
            try {
                sendAndCheck(UdsProtocol.makeDiagSessionCtrl(UdsProtocol.SESSION_FEATURE), UdsProtocol.SID_DIAG_SESSION_CTRL, "Feature Session 0x42")
            } catch (_: Exception) {}

            onProgress("Запрос списка опций (Routine 0x0F1F)...", 36f)
            try {
                sendAndCheck(UdsProtocol.makeRoutineCtrl(0x01, UdsProtocol.ROUTINE_FEATURE_LIST, byteArrayOf(0x04)), UdsProtocol.SID_ROUTINE_CTRL, "Query Features")
            } catch (_: Exception) {}

            // Phase 3: SecurityAccess & Feature Key (if present)
            if (keyBlob != null && keyBlob.isNotEmpty()) {
                requestSeed()
                onProgress("Отправка криптоключа (Level 0x14)...", 42f)
                sendAndCheck(UdsProtocol.makeSecurityKeySend(keyBlob), UdsProtocol.SID_SECURITY_ACCESS, "Send Key")

                onProgress("Запись привязки VIN (2E F1 90)...", 50f)
                sendAndCheck(UdsProtocol.makeWriteDid(UdsProtocol.DID_VIN, vin.toByteArray(Charsets.US_ASCII)), UdsProtocol.SID_WRITE_DATA_BY_ID, "Write VIN")
            } else {
                onProgress("Бесключевой режим: возврат в Default Session (10 01)...", 45f)
            }

            try {
                sendAndCheck(UdsProtocol.makeDiagSessionCtrl(UdsProtocol.SESSION_DEFAULT), UdsProtocol.SID_DIAG_SESSION_CTRL, "Default Session")
            } catch (_: Exception) {}

            // Phase 4: Intermediate Reboot & Service Activation
            onProgress("Перезагрузка ГУ (Hard Reset 0x11 0x01)...", 58f)
            try {
                transport.sendUds(UdsProtocol.makeEcuReset(0x01))
            } catch (_: Exception) {}

            onProgress("Ожидание перезагрузки блока (~20-30 сек)...", 63f)
            waitForReboot(55000)

            onProgress("Проверка VIN после перезагрузки (22 F1 90)...", 70f)
            try {
                sendAndCheck(UdsProtocol.makeReadDid(UdsProtocol.DID_VIN), UdsProtocol.SID_READ_DATA_BY_ID, "Verify VIN")
            } catch (_: Exception) {}

            onProgress("Проверка готовности SSH (Routine 0xA0F6 status)...", 74f)
            try {
                sendAndCheck(UdsProtocol.makeRoutineCtrl(0x03, UdsProtocol.ROUTINE_SSH_SERVICE), UdsProtocol.SID_ROUTINE_CTRL, "Check SSH Routine")
            } catch (_: Exception) {}

            onProgress("Проверка привязки VIN (Routine 0xA0FB status)...", 77f)
            try {
                sendAndCheck(UdsProtocol.makeRoutineCtrl(0x03, UdsProtocol.ROUTINE_SSH_VIN_CHECK), UdsProtocol.SID_ROUTINE_CTRL, "Check SSH VIN")
            } catch (_: Exception) {}

            onProgress("Запуск демона OpenSSH (Routine 0xA0F6 Start)...", 81f)
            sendAndCheck(UdsProtocol.makeRoutineCtrl(0x01, UdsProtocol.ROUTINE_SSH_SERVICE), UdsProtocol.SID_ROUTINE_CTRL, "Start SSH")

            onProgress("Сохранение конфигурации (Routine 0xA109 Start)...", 85f)
            sendAndCheck(UdsProtocol.makeRoutineCtrl(0x01, UdsProtocol.ROUTINE_SSH_PERSIST), UdsProtocol.SID_ROUTINE_CTRL, "Persist SSH")

            // Phase 5: Final Reboot & Verification
            onProgress("Финальная перезагрузка ГУ...", 90f)
            try {
                transport.sendUds(UdsProtocol.makeEcuReset(0x01))
            } catch (_: Exception) {}

            onProgress("Ожидание финальной загрузки...", 92f)
            waitForReboot(55000)

            onProgress("Проверка доступности порта 22...", 96f)
            var ok = false
            for (i in 1..15) {
                if (checkSshPort(2000)) {
                    ok = true
                    break
                }
                Thread.sleep(1000)
            }

            if (ok) {
                onProgress("УСПЕХ! Порт 22 открыт и принимает подключения!", 100f)
            }
            return ok
        } finally {
            transport.close()
        }
    }
}
