// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Read-only hardware & ELF diagnostic tool for EntryNav2 wired CarPlay (and optional safe CARPLAY pattern patcher).
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "evo_irq_guard.hpp"
#include "mfi_auth.hpp"
#include "usb_carplay.hpp"

namespace {

bool readBinaryFile(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path.c_str(), std::ios::in | std::ios::binary);
    if (!f.is_open()) return false;
    f.seekg(0, std::ios::end);
    const std::streamoff sz = f.tellg();
    if (sz <= 0 || sz > 64 * 1024 * 1024) return false;
    f.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(sz));
    f.read(reinterpret_cast<char*>(&out[0]), sz);
    return f.good();
}

bool writeBinaryFile(const std::string& path, const std::vector<uint8_t>& data) {
    std::ofstream f(path.c_str(), std::ios::out | std::ios::binary | std::ios::trunc);
    if (!f.is_open()) return false;
    f.write(reinterpret_cast<const char*>(&data[0]), static_cast<std::streamsize>(data.size()));
    return f.good();
}

void usage(const char* argv0) {
    printf(
        "Usage: %s [--mfi] [--usb] [--scan-elf <path>] [--patch-elf <in> <out>]\n"
        "  --mfi                   Probe /dev/i2c-* (0x10/0x11) for Apple MFi chip\n"
        "  --usb                   List Apple (05ac) USB devices & CarPlay iAP2/NCM interfaces\n"
        "  --scan-elf <path>       Scan CARPLAY ARM32 ELF for OpenWifiIAP (-6722) pattern (read-only)\n"
        "  --patch-elf <in> <out>  Write patched copy bypassing OpenWifiIAP (-6722)\n",
        argv0);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        usage(argv[0]);
        return 2;
    }
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--mfi")) {
            cp::I2cMfiAuthProvider mfi;
            cp::MfiDeviceInfo info;
            std::string err;
            if (mfi.probe(info, err)) {
                printf("MFi found: %s (dev=0x%02x fw=0x%02x proto=%u.%u id=0x%08x)\n", info.backend.c_str(),
                       info.deviceVersion, info.firmwareVersion, info.protoMajor, info.protoMinor, info.deviceId);
            } else {
                printf("MFi not found: %s\n", err.c_str());
                return 1;
            }
        } else if (!strcmp(argv[i], "--usb")) {
            const std::vector<evo::AppleUsbDevice> devs = evo::listAppleUsbDevices();
            printf("Apple USB devices found: %zu\n", devs.size());
            for (size_t k = 0; k < devs.size(); ++k) {
                cp::UsbIap2Endpoints eps;
                const bool ok = cp::parseAppleCarPlayDescriptors(
                    devs[k].descriptors.empty() ? nullptr : &devs[k].descriptors[0], devs[k].descriptors.size(), eps);
                printf("  %s %04x:%04x bus=%u dev=%u iap2=%s ncm=%s\n", devs[k].name.c_str(), devs[k].vendor,
                       devs[k].product, devs[k].bus, devs[k].device, (ok && eps.valid) ? "yes" : "no",
                       eps.hasNcm ? "yes" : "no");
            }
        } else if (!strcmp(argv[i], "--scan-elf") && i + 1 < argc) {
            std::vector<uint8_t> elf;
            if (!readBinaryFile(argv[++i], elf)) {
                fprintf(stderr, "Cannot read %s\n", argv[i]);
                return 1;
            }
            std::vector<evo::ElfPatchCandidate> cands;
            std::string summary;
            const bool found = evo::scanCarPlayOpenWifiIapPattern(elf, cands, summary);
            printf("%s\n", summary.c_str());
            for (size_t k = 0; k < cands.size(); ++k) {
                printf("  [0x%zx] 0x%08x -> 0x%08x (%s)\n", cands[k].fileOffset, cands[k].originalWord,
                       cands[k].patchedWord, cands[k].description.c_str());
            }
            return found ? 0 : 1;
        } else if (!strcmp(argv[i], "--patch-elf") && i + 2 < argc) {
            const char* inPath = argv[++i];
            const char* outPath = argv[++i];
            std::vector<uint8_t> elf;
            if (!readBinaryFile(inPath, elf)) {
                fprintf(stderr, "Cannot read %s\n", inPath);
                return 1;
            }
            std::vector<evo::ElfPatchCandidate> cands;
            std::string summary, err;
            if (!evo::scanCarPlayOpenWifiIapPattern(elf, cands, summary)) {
                fprintf(stderr, "Pattern not found: %s\n", summary.c_str());
                return 1;
            }
            if (!evo::applyElfPatches(elf, cands, err) || !writeBinaryFile(outPath, elf)) {
                fprintf(stderr, "Patch write failed: %s\n", err.c_str());
                return 1;
            }
            printf("Patched %zu instruction(s) -> %s\n", cands.size(), outPath);
        } else {
            usage(argv[0]);
            return 2;
        }
    }
    return 0;
}
