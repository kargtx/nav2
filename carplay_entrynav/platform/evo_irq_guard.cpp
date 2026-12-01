// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// EntryNav2 DRA72x IRQ affinity, AuxInUCM guard, GPIO 219 Bluetooth reset, and ARM ELF pattern scanner.
#include "evo_irq_guard.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#if !defined(_WIN32)
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace evo {

bool LinuxSystemOps::pathExists(const std::string& path) {
#if defined(_WIN32)
    FILE* f = fopen(path.c_str(), "rb");
    if (f) {
        fclose(f);
        return true;
    }
    return false;
#else
    struct stat st;
    return stat(path.c_str(), &st) == 0;
#endif
}

bool LinuxSystemOps::readText(const std::string& path, std::string& out) {
    out.clear();
    std::ifstream f(path.c_str(), std::ios::in | std::ios::binary);
    if (!f.is_open()) {
        return false;
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

bool LinuxSystemOps::writeText(const std::string& path, const std::string& content) {
    std::ofstream f(path.c_str(), std::ios::out | std::ios::binary | std::ios::trunc);
    if (!f.is_open()) {
        return false;
    }
    f.write(content.data(), static_cast<std::streamsize>(content.size()));
    f.flush();
    return f.good();
}

int LinuxSystemOps::runProgram(const std::vector<std::string>& args) {
#if defined(_WIN32)
    (void)args;
    return -1;
#else
    if (args.empty()) return -1;
    const pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        std::vector<char*> argv;
        for (size_t i = 0; i < args.size(); ++i) {
            argv.push_back(const_cast<char*>(args[i].c_str()));
        }
        argv.push_back(nullptr);
        execvp(argv[0], &argv[0]);
        _exit(127);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

void LinuxSystemOps::sleepMs(unsigned ms) {
#if defined(_WIN32)
    (void)ms;
#else
    usleep(ms * 1000u);
#endif
}

namespace {

std::string irqAffinityPath(unsigned irq) {
    char buf[64];
    snprintf(buf, sizeof(buf), "/proc/irq/%u/smp_affinity", irq);
    return buf;
}

std::string gpioPath(unsigned gpio, const char* leaf) {
    char buf[96];
    snprintf(buf, sizeof(buf), "/sys/class/gpio/gpio%u/%s", gpio, leaf);
    return buf;
}

uint32_t readLe32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

void writeLe32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFF);
}

}  // namespace

bool applyDra72xIrqAffinity(SystemOps& ops, int selfPid, IrqGuardReport& report) {
    report = IrqGuardReport();
    std::ostringstream detail;

    const std::string btPath = irqAffinityPath(kBtUartIrq);
    if (ops.pathExists(btPath) && ops.writeText(btPath, "1\n")) {
        report.btIrqPinned = true;
    } else {
        detail << "IRQ 104 affinity skipped; ";
    }

    const std::string usb1Path = irqAffinityPath(kUsbDwc3Irq1);
    const std::string usb2Path = irqAffinityPath(kUsbDwc3Irq2);
    const bool u1 = !ops.pathExists(usb1Path) || ops.writeText(usb1Path, "2\n");
    const bool u2 = !ops.pathExists(usb2Path) || ops.writeText(usb2Path, "2\n");
    if (u1 && u2 && (ops.pathExists(usb1Path) || ops.pathExists(usb2Path))) {
        report.usbIrqsPinned = true;
    } else {
        detail << "USB DWC3 IRQ 108/109 affinity skipped; ";
    }

    const std::string rpsPath = "/sys/class/net/usb0/queues/rx-0/rps_cpus";
    if (ops.pathExists(rpsPath) && ops.writeText(rpsPath, "2\n")) {
        report.usb0RpsPinned = true;
    }

    if (selfPid > 0) {
        char pidStr[32];
        snprintf(pidStr, sizeof(pidStr), "%d", selfPid);
        std::vector<std::string> cmd;
        cmd.push_back("taskset");
        cmd.push_back("-cp");
        cmd.push_back("1");
        cmd.push_back(pidStr);
        report.processPinned = (ops.runProgram(cmd) == 0);
    }

    report.detail = detail.str();
    return report.btIrqPinned || report.usbIrqsPinned || report.usb0RpsPinned;
}

bool suspendAuxInUcm(SystemOps& ops, bool pauseOnly) {
    std::vector<std::string> cmd;
    if (pauseOnly) {
        cmd.push_back("killall");
        cmd.push_back("-STOP");
        cmd.push_back("AuxInUCM");
    } else {
        cmd.push_back("systemctl");
        cmd.push_back("stop");
        cmd.push_back("USBConnectionManager");
    }
    return ops.runProgram(cmd) == 0;
}

bool resumeAuxInUcm(SystemOps& ops, bool pauseOnly) {
    std::vector<std::string> cmd;
    if (pauseOnly) {
        cmd.push_back("killall");
        cmd.push_back("-CONT");
        cmd.push_back("AuxInUCM");
    } else {
        cmd.push_back("systemctl");
        cmd.push_back("start");
        cmd.push_back("USBConnectionManager");
    }
    return ops.runProgram(cmd) == 0;
}

bool resetBluetoothGpio219(SystemOps& ops) {
    const std::string dirPath = gpioPath(kBtResetGpio, "direction");
    const std::string valPath = gpioPath(kBtResetGpio, "value");
    if (!ops.pathExists(valPath)) {
        char numStr[16];
        snprintf(numStr, sizeof(numStr), "%u", kBtResetGpio);
        if (!ops.writeText("/sys/class/gpio/export", numStr)) {
            return false;
        }
    }
    if (!ops.writeText(dirPath, "out\n") || !ops.writeText(valPath, "0\n")) {
        return false;
    }
    ops.sleepMs(100);
    if (!ops.writeText(valPath, "1\n")) {
        return false;
    }
    std::vector<std::string> restartBt;
    restartBt.push_back("killall");
    restartBt.push_back("-9");
    restartBt.push_back("evo_hli_socket");
    restartBt.push_back("btmbt");
    ops.runProgram(restartBt);
    return true;
}

bool scanCarPlayOpenWifiIapPattern(const std::vector<uint8_t>& elfBytes, std::vector<ElfPatchCandidate>& outCandidates,
                                   std::string& outSummary) {
    outCandidates.clear();
    if (elfBytes.size() < 64 || elfBytes[0] != 0x7F || elfBytes[1] != 'E' || elfBytes[2] != 'L' ||
        elfBytes[3] != 'F') {
        outSummary = "Not an ELF binary";
        return false;
    }
    if (elfBytes[4] != 1 || elfBytes[5] != 1) {  // ELF32 little-endian
        outSummary = "Expected 32-bit little-endian ARM ELF";
        return false;
    }
    const uint16_t machine = static_cast<uint16_t>(elfBytes[18] | (elfBytes[19] << 8));
    if (machine != 0x28) {  // EM_ARM
        outSummary = "Not an ARM ELF (EM_ARM=0x28)";
        return false;
    }

    // Look for literal constant -6722 (0xFFFFE5BE) in ARM literal pools and nearby BL + CMP R0, #0 + BNE/BEQ pairs,
    // plus symbol name "OpenWifiIAP" / "ExecuteConnPostProcess" to confirm target identity.
    const std::string rawStr(reinterpret_cast<const char*>(&elfBytes[0]), elfBytes.size());
    const bool hasOpenWifi = rawStr.find("OpenWifiIAP") != std::string::npos;
    const bool hasPostProc = rawStr.find("ExecuteConnPostProcess") != std::string::npos;

    std::vector<size_t> errConstOffsets;
    for (size_t off = 0; off + 4 <= elfBytes.size(); off += 4) {
        if (readLe32(&elfBytes[off]) == 0xFFFFE5BEu) {
            errConstOffsets.push_back(off);
        }
    }

    // For each literal -6722, scan preceding 512 bytes for ARM32 "BL <target>; CMP R0, #0" (0xE3500000) or
    // "MOV R0, #0" opportunity.
    for (size_t i = 0; i < errConstOffsets.size(); ++i) {
        const size_t poolOff = errConstOffsets[i];
        const size_t start = poolOff > 512 ? (poolOff - 512) : 0;
        for (size_t off = start; off + 8 <= poolOff; off += 4) {
            const uint32_t insn0 = readLe32(&elfBytes[off]);
            const uint32_t insn1 = readLe32(&elfBytes[off + 4]);
            const bool isBl = (insn0 & 0x0F000000u) == 0x0B000000u;
            const bool isCmpR0Zero = (insn1 == 0xE3500000u);
            if (isBl && isCmpR0Zero) {
                ElfPatchCandidate c;
                c.fileOffset = off;
                c.originalWord = insn0;
                c.patchedWord = 0xE3A00000u;  // ARM: MOV R0, #0 (success)
                char desc[128];
                snprintf(desc, sizeof(desc),
                         "Bypass OpenWifiIAP BL at 0x%zx -> MOV R0, #0 (near -6722 literal at 0x%zx)", off, poolOff);
                c.description = desc;
                outCandidates.push_back(c);
            }
        }
    }

    std::ostringstream ss;
    ss << "ARM32 ELF verified; OpenWifiIAP=" << (hasOpenWifi ? "yes" : "no")
       << ", ExecuteConnPostProcess=" << (hasPostProc ? "yes" : "no")
       << ", -6722 literals=" << errConstOffsets.size() << ", patch candidates=" << outCandidates.size();
    outSummary = ss.str();
    return hasOpenWifi && !outCandidates.empty();
}

bool applyElfPatches(std::vector<uint8_t>& elfBytes, const std::vector<ElfPatchCandidate>& candidates,
                     std::string& outError) {
    for (size_t i = 0; i < candidates.size(); ++i) {
        const ElfPatchCandidate& c = candidates[i];
        if (c.fileOffset + 4 > elfBytes.size()) {
            outError = "patch offset out of bounds";
            return false;
        }
        const uint32_t cur = readLe32(&elfBytes[c.fileOffset]);
        if (cur != c.originalWord) {
            outError = "original instruction word mismatch";
            return false;
        }
    }
    for (size_t i = 0; i < candidates.size(); ++i) {
        writeLe32(&elfBytes[candidates[i].fileOffset], candidates[i].patchedWord);
    }
    return true;
}

}  // namespace evo
