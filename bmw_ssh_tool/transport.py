"""
BMW ENET Socket Transport (Port 6801)
=====================================
Handles low-level TCP framing:
[Length: 4 bytes BE][Type: 2 bytes BE][Payload: Length bytes]
"""

import socket
import struct
import time
import logging

logger = logging.getLogger("bmw_ssh_tool.transport")

TYPE_DIAGNOSTIC_MSG = 0x0001  # Request or Indication
TYPE_ACKNOWLEDGE    = 0x0002  # Confirm / ACK of previous request

ADDR_TESTER = 0xF4  # Diagnostic Client (PC)
ADDR_HU     = 0x63  # Head Unit (HU_ENTRYNAV2 / HU_NBT)
ADDR_GW     = 0x10  # Gateway router


class ENETConnectionError(Exception):
    """Raised when transport connection fails or is severed unexpectedly."""
    pass


class ENETSocket:
    def __init__(self, host: str, port: int = 6801, timeout: float = 6.0):
        self.host = host
        self.port = port
        self.timeout = timeout
        self.sock: socket.socket | None = None

    def connect(self) -> None:
        """Establishes TCP connection to the head unit diagnostic port."""
        logger.info("Connecting to %s:%d...", self.host, self.port)
        self.close()
        try:
            self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            self.sock.settimeout(self.timeout)
            self.sock.connect((self.host, self.port))
            logger.info("TCP connected successfully.")
        except Exception as e:
            self.close()
            raise ENETConnectionError(f"Could not connect to {self.host}:{self.port}: {e}") from e

    def is_connected(self) -> bool:
        return self.sock is not None

    def close(self) -> None:
        """Closes the active socket."""
        if self.sock:
            try:
                self.sock.close()
            except Exception:
                pass
            self.sock = None

    def _recv_exact(self, num_bytes: int) -> bytes:
        """Reads exactly num_bytes from socket, raising ENETConnectionError on EOF."""
        if not self.sock:
            raise ENETConnectionError("Socket is not connected")
        buf = bytearray()
        while len(buf) < num_bytes:
            try:
                chunk = self.sock.recv(num_bytes - len(buf))
            except socket.timeout as e:
                raise TimeoutError(f"Socket timed out while waiting for {num_bytes - len(buf)} bytes") from e
            except OSError as e:
                raise ENETConnectionError(f"Socket error during recv: {e}") from e

            if not chunk:
                raise ENETConnectionError("Connection closed by peer")
            buf.extend(chunk)
        return bytes(buf)

    def send_frame(self, msg_type: int, payload: bytes) -> None:
        """Packages and transmits an ENET frame."""
        if not self.sock:
            raise ENETConnectionError("Cannot send: socket is not connected")
        
        # Frame format: [Length 4B BE][Type 2B BE][Payload]
        length = len(payload)
        header = struct.pack(">IH", length, msg_type)
        full_packet = header + payload
        
        logger.debug("TX [Type=0x%04X, Len=%d]: %s", msg_type, length, payload.hex())
        try:
            self.sock.sendall(full_packet)
        except OSError as e:
            raise ENETConnectionError(f"Socket error during send: {e}") from e

    def recv_frame(self, timeout: float | None = None) -> tuple[int, bytes]:
        """
        Receives the next complete ENET frame.
        Returns: (msg_type, payload)
        """
        orig_timeout = self.sock.gettimeout() if self.sock else self.timeout
        if timeout is not None and self.sock:
            self.sock.settimeout(timeout)

        try:
            header = self._recv_exact(6)
            length, msg_type = struct.unpack(">IH", header)
            payload = self._recv_exact(length) if length > 0 else b""
            logger.debug("RX [Type=0x%04X, Len=%d]: %s", msg_type, length, payload.hex())
            return msg_type, payload
        finally:
            if self.sock and timeout is not None:
                self.sock.settimeout(orig_timeout)

    def send_uds(self, uds_data: bytes, target_addr: int = ADDR_HU, source_addr: int = ADDR_TESTER, wait_ack: bool = True) -> None:
        """Wraps UDS payload with routing bytes [Src, Dst] and sends as Type 0x0001."""
        routing = bytes([source_addr, target_addr])
        payload = routing + uds_data
        self.send_frame(TYPE_DIAGNOSTIC_MSG, payload)

        if wait_ack:
            # Drain possible immediate ACK (Type 0x0002)
            # Some ECUs echo request back as ACK
            pass

    def recv_uds_response(self, expected_sid: int | None = None, timeout: float = 5.0) -> bytes:
        """
        Receives diagnostic frames, skipping Type 0x0002 (ACKs), until a diagnostic message (0x0001)
        with matching UDS response is found.
        Returns raw UDS payload (excluding 2 routing bytes).
        """
        start = time.time()
        while time.time() - start < timeout:
            remaining = max(0.1, timeout - (time.time() - start))
            msg_type, payload = self.recv_frame(timeout=remaining)
            
            if msg_type == TYPE_ACKNOWLEDGE:
                logger.debug("Received ACK (0x0002)")
                continue
            
            if msg_type == TYPE_DIAGNOSTIC_MSG and len(payload) >= 2:
                # Routing: [Src, Dst]
                # payload[2:] is UDS PDU
                uds_pdu = payload[2:]
                if not uds_pdu:
                    continue

                sid = uds_pdu[0]
                # Negative response check
                if sid == 0x7F:
                    req_sid = uds_pdu[1] if len(uds_pdu) > 1 else 0
                    nrc = uds_pdu[2] if len(uds_pdu) > 2 else 0
                    if nrc == 0x78:  # Response Pending, keep waiting
                        logger.info("UDS 0x78 Response Pending for SID 0x%02X...", req_sid)
                        continue
                    logger.warning("UDS Negative Response (0x7F): ReqSID=0x%02X, NRC=0x%02X", req_sid, nrc)
                    return uds_pdu

                if expected_sid is None or sid == expected_sid or sid == (expected_sid + 0x40):
                    return uds_pdu
                else:
                    logger.debug("Ignoring intermediate UDS frame with SID 0x%02X (expected 0x%02X)", sid, expected_sid or 0)

        raise TimeoutError(f"Timed out after {timeout:.1f}s waiting for UDS response (SID 0x{expected_sid or 0:02X})")
