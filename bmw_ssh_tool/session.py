"""
Session Orchestrator / Finite State Machine (FSM)
=================================================
Executes the complete multi-phase workflow to activate SSH on BMW EntryNav2.
"""

import socket
import time
import logging
from typing import Callable
from .transport import ENETSocket, ENETConnectionError, ADDR_HU, ADDR_TESTER
from .uds import (
    parse_response,
    make_read_did,
    make_write_did,
    make_routine_ctrl,
    make_ecu_reset,
    make_clear_dtc,
    make_security_seed_req,
    make_security_key_send,
    DID_VIN,
    DID_BOOTLOADER_ID,
    DID_ACTIVE_SESSION,
    DID_SERIAL_NUM,
    DID_SERIAL_SHORT,
    DID_FIRMWARE_STRING,
    DID_FSC_STATUS,
    ROUTINE_FEATURE_LIST,
    ROUTINE_FEATURE_PREPARE,
    ROUTINE_SSH_SERVICE,
    ROUTINE_SSH_PERSIST,
    ROUTINE_SERIAL_VERIFY,
    ROUTINE_SUB_START,
    ROUTINE_SUB_REQUEST_RESULT,
    SID_READ_DATA_BY_ID,
    SID_WRITE_DATA_BY_ID,
    SID_ROUTINE_CTRL,
    SID_SECURITY_ACCESS,
    SID_CLEAR_DTC,
    SID_ECU_RESET,
)

logger = logging.getLogger("bmw_ssh_tool.session")


class ActivationError(Exception):
    """Raised when an unrecoverable error or NRC occurs during activation."""
    pass


class ActivationSession:
    def __init__(
        self,
        host: str,
        port: int = 6801,
        key_blob: bytes | None = None,
        timeout: float = 6.0,
        reboot_timeout: float = 50.0,
        progress_cb: Callable[[str, float], None] | None = None,
    ):
        self.host = host
        self.port = port
        self.key_blob = key_blob
        self.timeout = timeout
        self.reboot_timeout = reboot_timeout
        self.progress_cb = progress_cb or (lambda msg, pct: None)
        
        self.transport = ENETSocket(host, port, timeout=timeout)
        self.vin: str | None = None
        self.firmware: str | None = None
        self.serial: str | None = None
        self.seed: bytes | None = None

    def _log_step(self, message: str, percent: float) -> None:
        logger.info("[%.0f%%] %s", percent, message)
        self.progress_cb(message, percent)

    def _send_and_check(self, payload: bytes, expected_sid: int, step_desc: str) -> bytes:
        """Sends a UDS request and verifies that the response is positive."""
        self.transport.send_uds(payload, target_addr=ADDR_HU, source_addr=ADDR_TESTER)
        raw_resp = self.transport.recv_uds_response(expected_sid=expected_sid, timeout=self.timeout)
        resp = parse_response(raw_resp, expected_sid)
        if not resp.is_positive:
            raise ActivationError(f"{step_desc} rejected by ECU with {resp.error_message} (NRC 0x{resp.nrc:02X})")
        return resp.data

    def _wait_for_reboot(self, reason: str = "ECU reboot") -> None:
        """Waits for ECU to go down and reconnects once socket is back online."""
        logger.info("Waiting for %s...", reason)
        self.transport.close()
        time.sleep(2.0)  # Grace period for ECU shutdown

        start_time = time.time()
        connected = False
        while time.time() - start_time < self.reboot_timeout:
            try:
                self.transport.connect()
                # Test diagnostic channel by reading active session DID
                self.transport.send_uds(make_read_did(DID_ACTIVE_SESSION))
                raw = self.transport.recv_uds_response(expected_sid=SID_READ_DATA_BY_ID, timeout=2.0)
                resp = parse_response(raw, SID_READ_DATA_BY_ID)
                if resp.is_positive:
                    connected = True
                    break
            except Exception:
                time.sleep(1.5)

        if not connected:
            raise ActivationError(f"ECU did not recover within {self.reboot_timeout:.0f} seconds after reboot")
        logger.info("ECU is back online!")

    def check_ssh_port(self, timeout: float = 3.0) -> bool:
        """Checks if TCP port 22 is open on the target."""
        try:
            with socket.create_connection((self.host, 22), timeout=timeout):
                return True
        except (OSError, TimeoutError):
            return False

    def run_identification(self) -> dict:
        """Phase 1: Connects and reads all hardware/software identification."""
        self._log_step("Connecting to diagnostic gateway...", 5.0)
        self.transport.connect()

        self._log_step("Reading vehicle identification number (VIN)...", 10.0)
        vin_data = self._send_and_check(make_read_did(DID_VIN), SID_READ_DATA_BY_ID, "Read VIN")
        # Strip DID echo if present
        if len(vin_data) >= 19 and vin_data[:2] == b"\xf1\x90":
            vin_data = vin_data[2:]
        self.vin = vin_data[:17].decode("ascii", errors="replace").strip()
        logger.info("Target VIN: %s", self.vin)

        self._log_step("Reading firmware build string...", 15.0)
        try:
            fw_data = self._send_and_check(make_read_did(DID_FIRMWARE_STRING), SID_READ_DATA_BY_ID, "Read Firmware")
            if len(fw_data) >= 2 and fw_data[:2] == b"\xd0\x3f":
                fw_data = fw_data[2:]
            self.firmware = fw_data.decode("ascii", errors="replace").strip("\x01\x00 ")
            logger.info("Target Firmware: %s", self.firmware)
        except Exception as e:
            logger.warning("Could not read firmware string: %e", e)

        self._log_step("Reading serial number...", 20.0)
        try:
            ser_data = self._send_and_check(make_read_did(DID_SERIAL_NUM), SID_READ_DATA_BY_ID, "Read Serial")
            if len(ser_data) >= 2 and ser_data[:2] == b"\xf1\x8c":
                ser_data = ser_data[2:]
            self.serial = ser_data.decode("ascii", errors="replace").strip()
        except Exception:
            pass

        return {
            "vin": self.vin,
            "firmware": self.firmware,
            "serial": self.serial,
        }

    def request_seed(self) -> bytes:
        """Requests SecurityAccess Seed (Level 0x13)."""
        self._log_step("Requesting SecurityAccess seed (Level 0x13)...", 30.0)
        seed_data = self._send_and_check(make_security_seed_req(), SID_SECURITY_ACCESS, "Request Seed")
        # seed_data starts with subfunction level 0x13
        if len(seed_data) >= 9 and seed_data[0] == 0x13:
            self.seed = seed_data[1:9]
        elif len(seed_data) >= 8:
            self.seed = seed_data[:8]
        else:
            raise ActivationError(f"Unexpected seed length ({len(seed_data)} bytes)")

        logger.info("Received Seed: %s", self.seed.hex())
        return self.seed

    def activate_ssh(self) -> bool:
        """
        Executes activation sequence:
        Identify -> Prepare -> (Optional SecurityAccess) -> Write -> Reboot 1 -> Activate -> Reboot 2 -> Verify
        """
        # Phase 1: Identify
        self.run_identification()

        # Phase 2: Prepare
        self._log_step("Querying installed features list (Routine 0x0F1F)...", 25.0)
        try:
            self._send_and_check(
                make_routine_ctrl(ROUTINE_SUB_START, ROUTINE_FEATURE_LIST, b"\x04"),
                SID_ROUTINE_CTRL,
                "Query Features",
            )
        except Exception as e:
            logger.warning("Feature list query warning (non-fatal): %s", e)

        self._log_step("Clearing diagnostic trouble codes (ClearDTC)...", 28.0)
        try:
            self._send_and_check(make_clear_dtc(), SID_CLEAR_DTC, "Clear DTCs")
        except Exception as e:
            logger.warning("ClearDTC warning (non-fatal): %s", e)

        self._log_step("Preparing activation storage (Routine 0x0F06)...", 30.0)
        try:
            self._send_and_check(
                make_routine_ctrl(ROUTINE_SUB_START, ROUTINE_FEATURE_PREPARE),
                SID_ROUTINE_CTRL,
                "Prepare Activation",
            )
        except Exception as e:
            logger.warning("Prepare activation routine warning: %s", e)

        # Phase 3: SecurityAccess & Feature Key Injection (if key is supplied)
        if self.key_blob:
            self.request_seed()
            self._log_step("Sending cryptographic activation key (Level 0x14)...", 40.0)
            self._send_and_check(
                make_security_key_send(self.key_blob),
                SID_SECURITY_ACCESS,
                "SecurityAccess Send Key",
            )
            logger.info("SecurityAccess accepted!")

            self._log_step("Writing VIN binding to activation record...", 50.0)
            self._send_and_check(
                make_write_did(DID_VIN, self.vin.encode("ascii")),
                SID_WRITE_DATA_BY_ID,
                "Write VIN Binding",
            )
        else:
            self._log_step("Бесключевой режим: прямой запуск сервисных рутин...", 40.0)

        # Phase 4: Intermediate Reboot & Service Activation
        self._log_step("Sending intermediate ECU Reset (Hard Reset 0x11 0x01)...", 60.0)
        try:
            self.transport.send_uds(make_ecu_reset(0x01))
        except Exception:
            pass  # Socket may close immediately
        
        self._wait_for_reboot("Intermediate ECU reboot")

        self._log_step("Verifying SSH enablement routine status (Routine 0xA0F6)...", 70.0)
        try:
            self._send_and_check(
                make_routine_ctrl(ROUTINE_SUB_REQUEST_RESULT, ROUTINE_SSH_SERVICE),
                SID_ROUTINE_CTRL,
                "Check SSH Routine Status",
            )
        except Exception as e:
            logger.warning("Check routine warning: %s", e)

        self._log_step("Starting SSH service daemon (Routine 0xA0F6 Start)...", 80.0)
        self._send_and_check(
            make_routine_ctrl(ROUTINE_SUB_START, ROUTINE_SSH_SERVICE),
            SID_ROUTINE_CTRL,
            "Start SSH Service",
        )

        self._log_step("Persisting SSH configuration across reboots (Routine 0xA109 Start)...", 85.0)
        self._send_and_check(
            make_routine_ctrl(ROUTINE_SUB_START, ROUTINE_SSH_PERSIST),
            SID_ROUTINE_CTRL,
            "Persist SSH Service",
        )

        # Phase 5: Final Reboot & Verification
        self._log_step("Sending final ECU Reset (0x11 0x01)...", 90.0)
        try:
            self.transport.send_uds(make_ecu_reset(0x01))
        except Exception:
            pass
        
        self._wait_for_reboot("Final ECU reboot")

        self._log_step("Verifying OpenSSH daemon on port 22...", 95.0)
        ssh_ok = False
        for _ in range(15):
            if self.check_ssh_port(timeout=2.0):
                ssh_ok = True
                break
            time.sleep(1.0)

        if ssh_ok:
            self._log_step("SSH port 22 is OPEN and responding!", 100.0)
            return True
        else:
            logger.warning("Port 22 did not respond immediately, but routines succeeded.")
            return False
