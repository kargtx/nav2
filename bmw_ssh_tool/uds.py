"""
UDS (ISO 14229) Protocol Constants & Builders for BMW EntryNav2
===============================================================
"""

import struct
from typing import NamedTuple

# Service Identifiers (SID)
SID_DIAG_SESSION_CTRL      = 0x10
SID_ECU_RESET              = 0x11
SID_CLEAR_DTC              = 0x14
SID_READ_DTC_INFO          = 0x19
SID_READ_DATA_BY_ID        = 0x22
SID_SECURITY_ACCESS        = 0x27
SID_WRITE_DATA_BY_ID       = 0x2E
SID_ROUTINE_CTRL           = 0x31
SID_NEGATIVE_RESPONSE      = 0x7F

# DIDs (Data Identifiers)
DID_VIN                    = 0xF190  # 17-char ASCII VIN
DID_BOOTLOADER_ID          = 0xF101  # Bootloader / software info
DID_ACTIVE_SESSION         = 0xF186  # Active Diagnostic Session state
DID_SERIAL_NUM             = 0xF18C  # Hardware Serial Number (e.g. 0000877530)
DID_SERIAL_SHORT           = 0x37FE  # 7-char short serial (e.g. WB54480)
DID_FIRMWARE_STRING        = 0xD03F  # Detailed OS / release build string
DID_FSC_STATUS             = 0x3F06  # FSC token / status block
DID_ETH_CONFIG             = 0x172A  # Ethernet IP/subnet/gateway config
DID_G_NUMBER               = 0x4002  # G-number hardware identifier (e.g. G1826E1R)

# Routine Identifiers
ROUTINE_FEATURE_LIST       = 0x0F1F  # Queries installed features table
ROUTINE_FEATURE_PREPARE    = 0x0F06  # Prepares feature activation storage
ROUTINE_SSH_SERVICE        = 0xA0F6  # Routine for checking/starting SSH daemon
ROUTINE_SSH_PERSIST        = 0xA109  # Routine for persisting SSH daemon configuration
ROUTINE_SERIAL_VERIFY      = 0xA0FB  # Routine for checking serial binding

# Routine Subfunctions
ROUTINE_SUB_START          = 0x01
ROUTINE_SUB_STOP           = 0x02
ROUTINE_SUB_REQUEST_RESULT = 0x03

# Security Access Levels
SEC_LEVEL_REQUEST_SEED     = 0x13
SEC_LEVEL_SEND_KEY         = 0x14

# NRC Descriptions (ISO 14229)
NRC_MAP = {
    0x10: "General Reject",
    0x11: "Service Not Supported",
    0x12: "Sub-function Not Supported",
    0x13: "Incorrect Message Length Or Invalid Format",
    0x14: "Response Too Long",
    0x21: "Busy Repeat Request",
    0x22: "Conditions Not Correct",
    0x24: "Request Sequence Error",
    0x31: "Request Out Of Range",
    0x33: "Security Access Denied",
    0x35: "Invalid Key",
    0x36: "Exceed Number Of Attempts",
    0x37: "Required Time Delay Not Expired",
    0x78: "Response Pending",
    0x7E: "Sub-function Not Supported In Active Session",
    0x7F: "Service Not Supported In Active Session",
}


class UDSResponse(NamedTuple):
    is_positive: bool
    sid: int
    nrc: int | None
    data: bytes

    @property
    def error_message(self) -> str:
        if self.is_positive or self.nrc is None:
            return "OK"
        return NRC_MAP.get(self.nrc, f"Unknown NRC (0x{self.nrc:02X})")


def parse_response(uds_pdu: bytes, requested_sid: int) -> UDSResponse:
    """Parses raw UDS response bytes into UDSResponse."""
    if not uds_pdu:
        raise ValueError("Empty UDS PDU")

    resp_sid = uds_pdu[0]
    if resp_sid == SID_NEGATIVE_RESPONSE:
        orig_sid = uds_pdu[1] if len(uds_pdu) > 1 else 0
        nrc = uds_pdu[2] if len(uds_pdu) > 2 else 0
        return UDSResponse(is_positive=False, sid=orig_sid, nrc=nrc, data=uds_pdu[3:])

    expected_pos = requested_sid + 0x40
    if resp_sid == expected_pos or resp_sid == requested_sid:
        return UDSResponse(is_positive=True, sid=resp_sid, nrc=None, data=uds_pdu[1:])

    # General positive response with non-standard match
    return UDSResponse(is_positive=True, sid=resp_sid, nrc=None, data=uds_pdu[1:])


def make_read_did(did: int) -> bytes:
    """Builds ReadDataByIdentifier (0x22) payload."""
    return bytes([SID_READ_DATA_BY_ID]) + struct.pack(">H", did)


def make_write_did(did: int, data: bytes) -> bytes:
    """Builds WriteDataByIdentifier (0x2E) payload."""
    return bytes([SID_WRITE_DATA_BY_ID]) + struct.pack(">H", did) + data


def make_routine_ctrl(subfunction: int, routine_id: int, parameters: bytes = b"") -> bytes:
    """Builds RoutineControl (0x31) payload."""
    return bytes([SID_ROUTINE_CTRL, subfunction]) + struct.pack(">H", routine_id) + parameters


def make_session_ctrl(session_type: int) -> bytes:
    """Builds DiagnosticSessionControl (0x10) payload."""
    return bytes([SID_DIAG_SESSION_CTRL, session_type])


def make_ecu_reset(reset_type: int = 0x01) -> bytes:
    """Builds ECUReset (0x11) payload."""
    return bytes([SID_ECU_RESET, reset_type])


def make_clear_dtc() -> bytes:
    """Builds ClearDiagnosticInformation (0x14 FF FF FF) payload."""
    return bytes([SID_CLEAR_DTC, 0xFF, 0xFF, 0xFF])


def make_security_seed_req() -> bytes:
    """Builds SecurityAccess Request Seed (0x27 13 FF FF FF FF) payload."""
    return bytes([SID_SECURITY_ACCESS, SEC_LEVEL_REQUEST_SEED, 0xFF, 0xFF, 0xFF, 0xFF])


def make_security_key_send(key_blob: bytes) -> bytes:
    """Builds SecurityAccess Send Key (0x27 14 <key_blob>) payload."""
    return bytes([SID_SECURITY_ACCESS, SEC_LEVEL_SEND_KEY]) + key_blob
