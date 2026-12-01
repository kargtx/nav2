package com.bmw.sshactivator

import android.net.Network
import java.io.InputStream
import java.io.OutputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.nio.ByteBuffer
import java.nio.ByteOrder

class EnetTransport(
    private val host: String,
    private val port: Int = 6801,
    private val timeoutMs: Int = 6000,
    private val network: Network? = null,
    private val localAddress: InetAddress? = null
) {
    private var socket: Socket? = null
    private var inputStream: InputStream? = null
    private var outputStream: OutputStream? = null

    companion object {
        const val TYPE_DIAGNOSTIC_MSG = 0x0001
        const val TYPE_ACKNOWLEDGE    = 0x0002
        const val ADDR_TESTER: Byte   = 0xF4.toByte()
        const val ADDR_HU: Byte       = 0x63.toByte()
    }

    fun connect() {
        close()
        val sock = if (network != null) {
            try {
                network.socketFactory.createSocket()
            } catch (_: Exception) {
                Socket().also { s ->
                    try { network.bindSocket(s) } catch (_: Exception) {}
                }
            }
        } else {
            Socket().also { s ->
                if (localAddress != null) {
                    try { s.bind(InetSocketAddress(localAddress, 0)) } catch (_: Exception) {}
                }
            }
        }
        sock.connect(InetSocketAddress(host, port), timeoutMs)
        sock.soTimeout = timeoutMs
        sock.tcpNoDelay = true
        this.socket = sock
        this.inputStream = sock.getInputStream()
        this.outputStream = sock.getOutputStream()
    }

    fun close() {
        try { socket?.close() } catch (_: Exception) {}
        socket = null
        inputStream = null
        outputStream = null
    }

    fun isConnected(): Boolean = socket?.isConnected == true && socket?.isClosed == false

    private fun readExact(numBytes: Int): ByteArray {
        val stream = inputStream ?: throw IllegalStateException("Socket not connected")
        val buffer = ByteArray(numBytes)
        var totalRead = 0
        while (totalRead < numBytes) {
            val read = stream.read(buffer, totalRead, numBytes - totalRead)
            if (read == -1) throw IllegalStateException("End of stream from ECU socket")
            totalRead += read
        }
        return buffer
    }

    fun sendFrame(msgType: Int, payload: ByteArray) {
        val stream = outputStream ?: throw IllegalStateException("Socket not connected")
        // Send 6-byte ENET header + payload in a single TCP write/segment (matches Python sendall)
        val packet = ByteBuffer.allocate(6 + payload.size).order(ByteOrder.BIG_ENDIAN)
        packet.putInt(payload.size)
        packet.putShort(msgType.toShort())
        packet.put(payload)

        synchronized(stream) {
            stream.write(packet.array())
            stream.flush()
        }
    }

    fun recvFrame(): Pair<Int, ByteArray> {
        val headerBytes = readExact(6)
        val header = ByteBuffer.wrap(headerBytes).order(ByteOrder.BIG_ENDIAN)
        val length = header.getInt()
        val msgType = header.getShort().toInt() and 0xFFFF
        if (length < 0 || length > 65536) {
            throw IllegalStateException("Некорректная длина кадра ENET: $length (type=0x${msgType.toString(16)})")
        }
        val payload = if (length > 0) readExact(length) else ByteArray(0)
        return Pair(msgType, payload)
    }

    fun sendUds(udsData: ByteArray, targetAddr: Byte = ADDR_HU, sourceAddr: Byte = ADDR_TESTER) {
        val payload = ByteArray(2 + udsData.size)
        payload[0] = sourceAddr
        payload[1] = targetAddr
        System.arraycopy(udsData, 0, payload, 2, udsData.size)
        sendFrame(TYPE_DIAGNOSTIC_MSG, payload)
    }

    fun recvUdsResponse(expectedSid: Int? = null, timeoutMs: Int = 6000): ByteArray {
        val deadline = System.currentTimeMillis() + timeoutMs
        val oldTimeout = socket?.soTimeout ?: timeoutMs

        try {
            while (System.currentTimeMillis() < deadline) {
                val remaining = Math.max(100, (deadline - System.currentTimeMillis()).toInt())
                socket?.soTimeout = remaining
                
                val (msgType, payload) = recvFrame()
                if (msgType == TYPE_ACKNOWLEDGE) {
                    continue // Skip ACK
                }

                if (msgType == TYPE_DIAGNOSTIC_MSG && payload.size >= 3) {
                    val udsPdu = payload.copyOfRange(2, payload.size)
                    val sid = udsPdu[0].toInt() and 0xFF

                    if (sid == 0x7F) {
                        val nrc = if (udsPdu.size > 2) udsPdu[2].toInt() and 0xFF else 0
                        if (nrc == 0x78) { // Response Pending
                            continue
                        }
                        return udsPdu
                    }

                    if (expectedSid == null || sid == expectedSid || sid == (expectedSid + 0x40)) {
                        return udsPdu
                    }
                }
            }
        } finally {
            socket?.soTimeout = oldTimeout
        }

        throw IllegalStateException("Timeout waiting for UDS response (SID 0x${expectedSid?.toString(16) ?: ""})")
    }
}
