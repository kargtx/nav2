package com.bmw.sshactivator

import java.nio.ByteBuffer
import java.nio.ByteOrder

object UdsProtocol {
    const val SID_DIAG_SESSION_CTRL = 0x10
    const val SID_ECU_RESET         = 0x11
    const val SID_CLEAR_DTC         = 0x14
    const val SID_READ_DATA_BY_ID   = 0x22
    const val SID_SECURITY_ACCESS   = 0x27
    const val SID_WRITE_DATA_BY_ID  = 0x2E
    const val SID_ROUTINE_CTRL      = 0x31

    const val DID_VIN               = 0xF190
    const val DID_ACTIVE_SESSION    = 0xF186
    const val DID_SERIAL_NUM        = 0xF18C
    const val DID_SHORT_VIN         = 0x37FE
    const val DID_FIRMWARE_STRING   = 0xD03F

    const val SESSION_DEFAULT       = 0x01
    const val SESSION_EXTENDED      = 0x03
    const val SESSION_FEATURE       = 0x42

    const val ROUTINE_FEATURE_LIST  = 0x0F1F
    const val ROUTINE_FEATURE_PREP  = 0x0F06
    const val ROUTINE_SSH_SERVICE   = 0xA0F6
    const val ROUTINE_SSH_VIN_CHECK = 0xA0FB
    const val ROUTINE_SSH_PERSIST   = 0xA109

    fun makeDiagSessionCtrl(sessionType: Int): ByteArray {
        return byteArrayOf(SID_DIAG_SESSION_CTRL.toByte(), sessionType.toByte())
    }

    fun makeReadDid(did: Int): ByteArray {
        val buf = ByteBuffer.allocate(3).order(ByteOrder.BIG_ENDIAN)
        buf.put(SID_READ_DATA_BY_ID.toByte())
        buf.putShort(did.toShort())
        return buf.array()
    }

    fun makeWriteDid(did: Int, data: ByteArray): ByteArray {
        val buf = ByteBuffer.allocate(3 + data.size).order(ByteOrder.BIG_ENDIAN)
        buf.put(SID_WRITE_DATA_BY_ID.toByte())
        buf.putShort(did.toShort())
        buf.put(data)
        return buf.array()
    }

    fun makeRoutineCtrl(subfunction: Int, routineId: Int, params: ByteArray = ByteArray(0)): ByteArray {
        val buf = ByteBuffer.allocate(4 + params.size).order(ByteOrder.BIG_ENDIAN)
        buf.put(SID_ROUTINE_CTRL.toByte())
        buf.put(subfunction.toByte())
        buf.putShort(routineId.toShort())
        if (params.isNotEmpty()) {
            buf.put(params)
        }
        return buf.array()
    }

    fun makeClearDtc(): ByteArray {
        return byteArrayOf(SID_CLEAR_DTC.toByte(), 0xFF.toByte(), 0xFF.toByte(), 0xFF.toByte())
    }

    fun makeSecuritySeedReq(): ByteArray {
        return byteArrayOf(SID_SECURITY_ACCESS.toByte(), 0x13, 0xFF.toByte(), 0xFF.toByte(), 0xFF.toByte(), 0xFF.toByte())
    }

    fun makeSecurityKeySend(keyBlob: ByteArray): ByteArray {
        val buf = ByteArray(2 + keyBlob.size)
        buf[0] = SID_SECURITY_ACCESS.toByte()
        buf[1] = 0x14 // Subfunction SendKey
        System.arraycopy(keyBlob, 0, buf, 2, keyBlob.size)
        return buf
    }

    fun makeEcuReset(resetType: Int = 0x01): ByteArray {
        return byteArrayOf(SID_ECU_RESET.toByte(), resetType.toByte())
    }
}
