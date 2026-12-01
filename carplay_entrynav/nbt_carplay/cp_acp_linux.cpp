// Linux MFi Auth adapter for nbt_carplay (uses cp::I2cMfiAuthProvider / SocketMfiAuthProvider).
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "../core/mfi_auth.hpp"
#include "../platform/service_contract.hpp"

extern "C" {
#include "cp.h"
}

namespace {

std::unique_ptr<cp::MfiAuthProvider> g_mfi;
std::vector<uint8_t> g_cert;
cp::MfiDeviceInfo g_info;
bool g_opened = false;

std::unique_ptr<cp::MfiAuthProvider> makeProvider() {
    std::string spec;
    std::ifstream f(evo::contract::kMfiDeviceFile);
    if (f.is_open()) {
        std::getline(f, spec);
        while (!spec.empty() && (spec.back() == '\r' || spec.back() == '\n' || spec.back() == ' ')) {
            spec.pop_back();
        }
    }
    if (spec.rfind("unix:", 0) == 0) {
        return std::unique_ptr<cp::MfiAuthProvider>(new cp::SocketMfiAuthProvider(spec.substr(5)));
    }
    if (!spec.empty()) {
        std::string bus = spec;
        uint8_t addr = 0;
        const size_t colon = spec.find(':');
        if (colon != std::string::npos) {
            bus = spec.substr(0, colon);
            addr = static_cast<uint8_t>(strtoul(spec.substr(colon + 1).c_str(), nullptr, 0));
        }
        return std::unique_ptr<cp::MfiAuthProvider>(new cp::I2cMfiAuthProvider(bus, addr));
    }
    return std::unique_ptr<cp::MfiAuthProvider>(new cp::I2cMfiAuthProvider());
}

}  // namespace

extern "C" int acp_open(void) {
    if (g_opened) return 0;
    if (!g_mfi) g_mfi = makeProvider();
    std::string err;
    if (!g_mfi->probe(g_info, err)) {
        say("acp: %s", err.c_str());
        return -1;
    }
    if (!g_mfi->readCertificate(g_cert, err) || g_cert.empty()) {
        say("acp: certificate read failed: %s", err.c_str());
        return -1;
    }
    g_opened = true;
    say("acp: ready %s (%u bytes cert, proto %u.%u)", g_info.backend.c_str(),
        static_cast<unsigned>(g_cert.size()), g_info.protoMajor, g_info.protoMinor);
    return 0;
}

extern "C" int acp_cert(const unsigned char** cert, unsigned* n) {
    if (acp_open() != 0) return -1;
    *cert = g_cert.empty() ? nullptr : &g_cert[0];
    *n = static_cast<unsigned>(g_cert.size());
    return 0;
}

extern "C" int acp_major(void) {
    return g_info.protoMajor ? static_cast<int>(g_info.protoMajor) : 2;
}

extern "C" int acp_sign(const unsigned char* challenge, unsigned clen, unsigned char* sig, unsigned* slen) {
    if (acp_open() != 0 || !challenge || !sig || !slen) return -1;
    std::vector<uint8_t> out;
    std::string err;
    if (!g_mfi->signChallenge(challenge, clen, out, err) || out.empty() || out.size() > 128) {
        say("acp: sign failed: %s", err.c_str());
        return -1;
    }
    memcpy(sig, &out[0], out.size());
    *slen = static_cast<unsigned>(out.size());
    return 0;
}
