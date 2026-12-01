// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// EntryNav2 DRA72x stability guard & optional stock binary pattern patcher:
//   - IRQ affinity isolation (BT UART IRQ 104 -> CPU 0; USB DWC3 IRQ 108/109 -> CPU 1; usb0 RPS -> CPU 1)
//   - Safe AuxInUCM pause/resume while 48890000.usb is in gadget mode (prevents 100% CPU -ENODEV tight loop)
//   - GPIO 219 Bluetooth module hardware reset
//   - Pattern-based ARM ELF analyzer/patcher for /usr/local/bin/CARPLAY (OpenWifiIAP -6722 bypass)
#ifndef CP_ENTRYNAV_PLATFORM_EVO_IRQ_GUARD_HPP
#define CP_ENTRYNAV_PLATFORM_EVO_IRQ_GUARD_HPP

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace evo {

// Injectable OS interface for unit testing IRQ affinity, sysfs, GPIO, and AuxInUCM lifecycle on the host.
class SystemOps {
public:
    virtual ~SystemOps() {}
    virtual bool pathExists(const std::string& path) = 0;
    virtual bool readText(const std::string& path, std::string& out) = 0;
    virtual bool writeText(const std::string& path, const std::string& content) = 0;
    virtual int runProgram(const std::vector<std::string>& args) = 0;
    virtual void sleepMs(unsigned ms) = 0;
};

class LinuxSystemOps : public SystemOps {
public:
    bool pathExists(const std::string& path) override;
    bool readText(const std::string& path, std::string& out) override;
    bool writeText(const std::string& path, const std::string& content) override;
    int runProgram(const std::vector<std::string>& args) override;
    void sleepMs(unsigned ms) override;
};

struct IrqGuardReport {
    bool btIrqPinned;
    bool usbIrqsPinned;
    bool usb0RpsPinned;
    bool processPinned;
    bool auxInPaused;
    std::string detail;
    IrqGuardReport()
        : btIrqPinned(false),
          usbIrqsPinned(false),
          usb0RpsPinned(false),
          processPinned(false),
          auxInPaused(false) {}
};

// DRA72x hardware constants (see memory.md)
const unsigned kBtUartIrq = 104;
const unsigned kUsbDwc3Irq1 = 108;
const unsigned kUsbDwc3Irq2 = 109;
const unsigned kBtResetGpio = 219;

// Applies CPU affinity isolation: IRQ 104 -> CPU 0 ("1"), IRQ 108/109 -> CPU 1 ("2"), usb0 RPS -> "2".
bool applyDra72xIrqAffinity(SystemOps& ops, int selfPid, IrqGuardReport& report);

// Suspends AuxInUCM (SIGSTOP or systemctl stop USBConnectionManager) before switching 48890000.usb to gadget mode,
// and restores it when returning to host mode.
bool suspendAuxInUcm(SystemOps& ops, bool pauseOnly = true);
bool resumeAuxInUcm(SystemOps& ops, bool pauseOnly = true);

// Hardware-resets the Bluetooth/Combo chip on GPIO 219 (active low 100 ms) and restarts evo_hli_socket / btmbt.
bool resetBluetoothGpio219(SystemOps& ops);

// ---- Pattern-based ARM ELF analyzer/patcher (for stock /usr/local/bin/CARPLAY when desired) ------------------------
struct ElfPatchCandidate {
    size_t fileOffset;
    uint32_t originalWord;
    uint32_t patchedWord;
    std::string description;
};

// Scans an ARM32 ELF binary buffer for a known pattern (e.g., error -6722 = 0xFFFFE5BE literal load / branch
// after OpenWifiIAP in CConnection::ExecuteConnPostProcess) and proposes non-destructive NOP / MOV R0, #0 patches.
bool scanCarPlayOpenWifiIapPattern(const std::vector<uint8_t>& elfBytes, std::vector<ElfPatchCandidate>& outCandidates,
                                   std::string& outSummary);

// Applies candidate patches to a mutable ELF buffer; returns false on out-of-range or originalWord mismatch.
bool applyElfPatches(std::vector<uint8_t>& elfBytes, const std::vector<ElfPatchCandidate>& candidates,
                     std::string& outError);

}  // namespace evo

#endif  // CP_ENTRYNAV_PLATFORM_EVO_IRQ_GUARD_HPP
