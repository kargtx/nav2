// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Apple MFi Authentication Coprocessor implementations.
#include "mfi_auth.hpp"

#include <cerrno>
#include <cstdio>
#include <cstring>

#include "cp_crypto.hpp"

#if !defined(_WIN32)
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace cp {

// ---- I2cMfiAuthProvider ---------------------------------------------------------------------------------------------

I2cMfiAuthProvider::I2cMfiAuthProvider(const std::string& busPath, uint8_t addr)
    : busPath_(busPath), addr_(addr), found_(false) {}

bool I2cMfiAuthProvider::readReg(int fd, uint8_t reg, uint8_t* buf, size_t len) const {
#if defined(_WIN32)
    (void)fd;
    (void)reg;
    (void)buf;
    (void)len;
    return false;
#else
    for (int attempt = 0; attempt < 5; ++attempt) {
        bool wrote = false;
        for (int wtry = 0; wtry < 15; ++wtry) {
            if (write(fd, &reg, 1) == 1) {
                wrote = true;
                break;
            }
            usleep(1000);
        }
        if (!wrote) {
            continue;
        }
        for (int rtry = 0; rtry < 20; ++rtry) {
            usleep(1000);
            size_t got = 0;
            bool ok = true;
            while (got < len) {
                const ssize_t n = read(fd, buf + got, len - got);
                if (n <= 0) {
                    ok = false;
                    break;
                }
                got += static_cast<size_t>(n);
            }
            if (ok && got == len) {
                return true;
            }
        }
    }
    return false;
#endif
}

bool I2cMfiAuthProvider::writeReg(int fd, uint8_t reg, const uint8_t* buf, size_t len) const {
#if defined(_WIN32)
    (void)fd;
    (void)reg;
    (void)buf;
    (void)len;
    return false;
#else
    std::vector<uint8_t> msg(1 + len);
    msg[0] = reg;
    if (len && buf) {
        memcpy(&msg[1], buf, len);
    }
    return write(fd, &msg[0], msg.size()) == static_cast<ssize_t>(msg.size());
#endif
}

bool I2cMfiAuthProvider::ensureFound(std::string& error) {
    if (found_) {
        return true;
    }
#if defined(_WIN32)
    error = "I2C MFi coprocessor unavailable on Windows host";
    return false;
#else
    std::vector<std::string> buses;
    if (!busPath_.empty()) {
        buses.push_back(busPath_);
    } else {
        for (int i = 0; i <= 9; ++i) {
            char p[32];
            snprintf(p, sizeof(p), "/dev/i2c-%d", i);
            buses.push_back(p);
        }
    }
    std::vector<uint8_t> addrs;
    if (addr_ != 0) {
        addrs.push_back(addr_);
    } else {
        addrs.push_back(kMfiI2cAddrPrimary);
        addrs.push_back(kMfiI2cAddrSecondary);
        addrs.push_back(0x20);
    }

    for (size_t bi = 0; bi < buses.size(); ++bi) {
        const int fd = open(buses[bi].c_str(), O_RDWR);
        if (fd < 0) {
            continue;
        }
        for (size_t ai = 0; ai < addrs.size(); ++ai) {
            if (ioctl(fd, I2C_SLAVE, addrs[ai]) < 0) {
                if (errno != EBUSY || ioctl(fd, I2C_SLAVE_FORCE, addrs[ai]) < 0) {
                    continue;
                }
            }
            uint8_t hdr[8] = {0};
            bool gotHdr = false;
            for (int t = 0; t < 3; ++t) {
                if (readReg(fd, kMfiRegDeviceVersion, hdr, 8) && hdr[0] != 0xff) {
                    gotHdr = true;
                    break;
                }
            }
            if (gotHdr && (hdr[2] == 2 || hdr[2] == 3)) {
                busPath_ = buses[bi];
                addr_ = addrs[ai];
                found_ = true;
                cachedInfo_.present = true;
                char backendBuf[64];
                snprintf(backendBuf, sizeof(backendBuf), "%s@0x%02x", busPath_.c_str(), addr_);
                cachedInfo_.backend = backendBuf;
                cachedInfo_.deviceVersion = hdr[0];
                cachedInfo_.firmwareVersion = hdr[1];
                cachedInfo_.protoMajor = hdr[2];
                cachedInfo_.protoMinor = hdr[3];
                cachedInfo_.deviceId = (static_cast<uint32_t>(hdr[4]) << 24) | (static_cast<uint32_t>(hdr[5]) << 16) |
                                       (static_cast<uint32_t>(hdr[6]) << 8) | static_cast<uint32_t>(hdr[7]);
                close(fd);
                return true;
            }
        }
        close(fd);
    }
    error = "No Apple MFi coprocessor found on /dev/i2c-* (0x10/0x11)";
    return false;
#endif
}

bool I2cMfiAuthProvider::probe(MfiDeviceInfo& info, std::string& error) {
    if (!ensureFound(error)) {
        info = MfiDeviceInfo();
        return false;
    }
    info = cachedInfo_;
    return true;
}

bool I2cMfiAuthProvider::readCertificate(std::vector<uint8_t>& outCert, std::string& error) {
    outCert.clear();
    if (!ensureFound(error)) {
        return false;
    }
#if defined(_WIN32)
    return false;
#else
    const int fd = open(busPath_.c_str(), O_RDWR);
    if (fd < 0) {
        error = std::string("open ") + busPath_ + ": " + strerror(errno);
        return false;
    }
    if (ioctl(fd, I2C_SLAVE, addr_) < 0) {
        error = std::string("ioctl I2C_SLAVE: ") + strerror(errno);
        close(fd);
        return false;
    }
    uint8_t lenBuf[2] = {0, 0};
    if (!readReg(fd, kMfiRegAccCertDataLen, lenBuf, 2)) {
        error = "failed to read MFi certificate length";
        close(fd);
        return false;
    }
    const size_t certLen = (static_cast<size_t>(lenBuf[0]) << 8) | lenBuf[1];
    if (certLen == 0 || certLen > 2048) {
        error = "invalid MFi certificate length";
        close(fd);
        return false;
    }
    outCert.reserve(certLen);
    uint8_t pageReg = kMfiRegAccCertDataStart;
    while (outCert.size() < certLen && pageReg <= 0x3A) {
        const size_t rem = certLen - outCert.size();
        const size_t take = rem > 128 ? 128 : rem;
        uint8_t page[128];
        if (!readReg(fd, pageReg, page, take)) {
            error = "failed reading MFi certificate page";
            outCert.clear();
            close(fd);
            return false;
        }
        outCert.insert(outCert.end(), page, page + take);
        ++pageReg;
    }
    close(fd);
    return outCert.size() == certLen;
#endif
}

bool I2cMfiAuthProvider::signChallenge(const uint8_t* challenge, size_t challengeLen, std::vector<uint8_t>& outSig,
                                       std::string& error) {
    outSig.clear();
    if (!challenge || challengeLen == 0 || challengeLen > 128) {
        error = "invalid MFi challenge length";
        return false;
    }
    if (!ensureFound(error)) {
        return false;
    }
#if defined(_WIN32)
    return false;
#else
    const int fd = open(busPath_.c_str(), O_RDWR);
    if (fd < 0) {
        error = std::string("open ") + busPath_ + ": " + strerror(errno);
        return false;
    }
    if (ioctl(fd, I2C_SLAVE, addr_) < 0) {
        error = std::string("ioctl I2C_SLAVE: ") + strerror(errno);
        close(fd);
        return false;
    }
    uint8_t chLen[2] = {static_cast<uint8_t>((challengeLen >> 8) & 0xFF), static_cast<uint8_t>(challengeLen & 0xFF)};
    if (!writeReg(fd, kMfiRegChallengeDataLen, chLen, 2) ||
        !writeReg(fd, kMfiRegChallengeData, challenge, challengeLen)) {
        error = "failed writing MFi challenge";
        close(fd);
        return false;
    }
    const uint8_t startCmd = 0x01;
    if (!writeReg(fd, kMfiRegAuthControlStatus, &startCmd, 1)) {
        error = "failed starting MFi signature generation";
        close(fd);
        return false;
    }
    bool done = false;
    for (int i = 0; i < 40; ++i) {
        usleep(10000);
        uint8_t st = 0;
        if (readReg(fd, kMfiRegAuthControlStatus, &st, 1) && ((st >> 4) & 0x07) == 0x01) {
            done = true;
            break;
        }
    }
    if (!done) {
        error = "MFi signature generation timed out";
        close(fd);
        return false;
    }
    uint8_t sigLenBuf[2] = {0, 0};
    if (!readReg(fd, kMfiRegSignatureDataLen, sigLenBuf, 2)) {
        error = "failed reading MFi signature length";
        close(fd);
        return false;
    }
    const size_t sigLen = (static_cast<size_t>(sigLenBuf[0]) << 8) | sigLenBuf[1];
    if (sigLen == 0 || sigLen > 512) {
        error = "invalid MFi signature length";
        close(fd);
        return false;
    }
    outSig.resize(sigLen);
    if (!readReg(fd, kMfiRegSignatureData, &outSig[0], sigLen)) {
        error = "failed reading MFi signature bytes";
        outSig.clear();
        close(fd);
        return false;
    }
    close(fd);
    return true;
#endif
}

// ---- SocketMfiAuthProvider ------------------------------------------------------------------------------------------

SocketMfiAuthProvider::SocketMfiAuthProvider(const std::string& socketPath) : socketPath_(socketPath) {}

bool SocketMfiAuthProvider::probe(MfiDeviceInfo& info, std::string& error) {
#if defined(_WIN32)
    (void)info;
    error = "Unix socket MFi proxy unavailable on Windows host";
    return false;
#else
    if (socketPath_.empty() || socketPath_.size() >= sizeof(sockaddr_un::sun_path)) {
        error = "invalid MFi socket path";
        return false;
    }
    const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        error = strerror(errno);
        return false;
    }
    sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, socketPath_.c_str(), sizeof(addr.sun_path) - 1);
    const bool ok = connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0;
    if (!ok) {
        error = std::string("connect ") + socketPath_ + ": " + strerror(errno);
    } else {
        info = MfiDeviceInfo();
        info.present = true;
        info.backend = "unix:" + socketPath_;
        info.protoMajor = 2;
    }
    close(fd);
    return ok;
#endif
}

bool SocketMfiAuthProvider::readCertificate(std::vector<uint8_t>& outCert, std::string& error) {
    outCert.clear();
#if defined(_WIN32)
    error = "Unix socket MFi proxy unavailable on Windows host";
    return false;
#else
    const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        error = strerror(errno);
        return false;
    }
    sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, socketPath_.c_str(), sizeof(addr.sun_path) - 1);
    if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        error = strerror(errno);
        close(fd);
        return false;
    }
    const char req[] = "CERT\n";
    if (write(fd, req, sizeof(req) - 1) != sizeof(req) - 1) {
        error = "write CERT failed";
        close(fd);
        return false;
    }
    uint8_t lenBuf[2] = {0, 0};
    if (read(fd, lenBuf, 2) != 2) {
        error = "read cert length failed";
        close(fd);
        return false;
    }
    const size_t n = (static_cast<size_t>(lenBuf[0]) << 8) | lenBuf[1];
    if (n == 0 || n > 2048) {
        error = "invalid remote cert length";
        close(fd);
        return false;
    }
    outCert.resize(n);
    size_t off = 0;
    while (off < n) {
        const ssize_t r = read(fd, &outCert[off], n - off);
        if (r <= 0) {
            error = "truncated remote cert";
            outCert.clear();
            close(fd);
            return false;
        }
        off += static_cast<size_t>(r);
    }
    close(fd);
    return true;
#endif
}

bool SocketMfiAuthProvider::signChallenge(const uint8_t* challenge, size_t challengeLen, std::vector<uint8_t>& outSig,
                                          std::string& error) {
    outSig.clear();
#if defined(_WIN32)
    (void)challenge;
    (void)challengeLen;
    error = "Unix socket MFi proxy unavailable on Windows host";
    return false;
#else
    if (!challenge || challengeLen == 0 || challengeLen > 128) {
        error = "invalid challenge length";
        return false;
    }
    const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        error = strerror(errno);
        return false;
    }
    sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, socketPath_.c_str(), sizeof(addr.sun_path) - 1);
    if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        error = strerror(errno);
        close(fd);
        return false;
    }
    std::string req = "SIGN ";
    static const char kHex[] = "0123456789abcdef";
    for (size_t i = 0; i < challengeLen; ++i) {
        req.push_back(kHex[(challenge[i] >> 4) & 0x0F]);
        req.push_back(kHex[challenge[i] & 0x0F]);
    }
    req.push_back('\n');
    if (write(fd, req.data(), req.size()) != static_cast<ssize_t>(req.size())) {
        error = "write SIGN failed";
        close(fd);
        return false;
    }
    uint8_t lenBuf[2] = {0, 0};
    if (read(fd, lenBuf, 2) != 2) {
        error = "read sig length failed";
        close(fd);
        return false;
    }
    const size_t n = (static_cast<size_t>(lenBuf[0]) << 8) | lenBuf[1];
    if (n == 0 || n > 512) {
        error = "invalid remote sig length";
        close(fd);
        return false;
    }
    outSig.resize(n);
    size_t off = 0;
    while (off < n) {
        const ssize_t r = read(fd, &outSig[off], n - off);
        if (r <= 0) {
            error = "truncated remote sig";
            outSig.clear();
            close(fd);
            return false;
        }
        off += static_cast<size_t>(r);
    }
    close(fd);
    return true;
#endif
}

// ---- MockMfiAuthProvider --------------------------------------------------------------------------------------------

MockMfiAuthProvider::MockMfiAuthProvider(bool available) : available_(available) {
    // Minimal synthetic X.509 DER-like certificate blob for tests
    static const uint8_t kDefaultMockCert[] = {0x30, 0x82, 0x00, 0x20, 'M', 'F', 'I', '-', 'M', 'O', 'C', 'K',
                                               0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
    cert_.assign(kDefaultMockCert, kDefaultMockCert + sizeof(kDefaultMockCert));
}

bool MockMfiAuthProvider::probe(MfiDeviceInfo& info, std::string& error) {
    if (!available_) {
        info = MfiDeviceInfo();
        error = "Mock MFi coprocessor disabled";
        return false;
    }
    info.present = true;
    info.backend = "mock";
    info.deviceVersion = 0x05;
    info.firmwareVersion = 0x01;
    info.protoMajor = 2;
    info.protoMinor = 0;
    info.deviceId = 0x00000200u;
    return true;
}

bool MockMfiAuthProvider::readCertificate(std::vector<uint8_t>& outCert, std::string& error) {
    if (!available_) {
        error = "Mock MFi coprocessor disabled";
        return false;
    }
    outCert = cert_;
    return true;
}

bool MockMfiAuthProvider::signChallenge(const uint8_t* challenge, size_t challengeLen, std::vector<uint8_t>& outSig,
                                        std::string& error) {
    if (!available_) {
        error = "Mock MFi coprocessor disabled";
        return false;
    }
    if (!challenge || challengeLen == 0) {
        error = "empty challenge";
        return false;
    }
    uint8_t digest[64];
    sha512(challenge, challengeLen, digest);
    outSig.assign(digest, digest + 64);  // 64-byte deterministic signature for tests
    return true;
}

}  // namespace cp
