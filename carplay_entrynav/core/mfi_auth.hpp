// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Apple MFi Authentication Coprocessor abstraction (I2C /dev/i2c-N, external socket proxy, and test mock).
#ifndef CP_ENTRYNAV_CORE_MFI_AUTH_HPP
#define CP_ENTRYNAV_CORE_MFI_AUTH_HPP

#include <stdint.h>

#include <string>
#include <vector>

namespace cp {

// Apple MFi Authentication Coprocessor (CP2.0C / CP3.0) register addresses on I2C
const uint8_t kMfiI2cAddrPrimary = 0x10;
const uint8_t kMfiI2cAddrSecondary = 0x11;

const uint8_t kMfiRegDeviceVersion = 0x00;
const uint8_t kMfiRegFirmwareVersion = 0x01;
const uint8_t kMfiRegAuthProtoMajor = 0x02;
const uint8_t kMfiRegAuthProtoMinor = 0x03;
const uint8_t kMfiRegDeviceId = 0x04;
const uint8_t kMfiRegErrorCode = 0x05;
const uint8_t kMfiRegAuthControlStatus = 0x10;
const uint8_t kMfiRegSignatureDataLen = 0x11;
const uint8_t kMfiRegSignatureData = 0x12;
const uint8_t kMfiRegChallengeDataLen = 0x20;
const uint8_t kMfiRegChallengeData = 0x21;
const uint8_t kMfiRegAccCertDataLen = 0x30;
const uint8_t kMfiRegAccCertDataStart = 0x31;  // 0x31..0x3A (128-byte pages)

struct MfiDeviceInfo {
    bool present;
    std::string backend;      // e.g. "/dev/i2c-2@0x10", "unix:/tmp/mfi.sock", "mock"
    uint8_t deviceVersion;
    uint8_t firmwareVersion;
    uint8_t protoMajor;
    uint8_t protoMinor;
    uint32_t deviceId;
    MfiDeviceInfo()
        : present(false), deviceVersion(0), firmwareVersion(0), protoMajor(0), protoMinor(0), deviceId(0) {}
};

class MfiAuthProvider {
public:
    virtual ~MfiAuthProvider() {}
    virtual bool probe(MfiDeviceInfo& info, std::string& error) = 0;
    virtual bool readCertificate(std::vector<uint8_t>& outCert, std::string& error) = 0;
    virtual bool signChallenge(const uint8_t* challenge, size_t challengeLen, std::vector<uint8_t>& outSig,
                               std::string& error) = 0;
};

// Linux /dev/i2c-* Apple MFi Coprocessor driver (auto-probes /dev/i2c-0..9 at 0x10 and 0x11 when busPath is empty).
class I2cMfiAuthProvider : public MfiAuthProvider {
public:
    I2cMfiAuthProvider(const std::string& busPath = "", uint8_t addr = 0);
    bool probe(MfiDeviceInfo& info, std::string& error) override;
    bool readCertificate(std::vector<uint8_t>& outCert, std::string& error) override;
    bool signChallenge(const uint8_t* challenge, size_t challengeLen, std::vector<uint8_t>& outSig,
                       std::string& error) override;

private:
    bool ensureFound(std::string& error);
    bool readReg(int fd, uint8_t reg, uint8_t* buf, size_t len) const;
    bool writeReg(int fd, uint8_t reg, const uint8_t* buf, size_t len) const;

    std::string busPath_;
    uint8_t addr_;
    bool found_;
    MfiDeviceInfo cachedInfo_;
};

// External MFi daemon/dongle bridge over Unix stream socket ("CERT\n" -> len+bytes, "SIGN <hex>\n" -> len+bytes).
class SocketMfiAuthProvider : public MfiAuthProvider {
public:
    explicit SocketMfiAuthProvider(const std::string& socketPath);
    bool probe(MfiDeviceInfo& info, std::string& error) override;
    bool readCertificate(std::vector<uint8_t>& outCert, std::string& error) override;
    bool signChallenge(const uint8_t* challenge, size_t challengeLen, std::vector<uint8_t>& outSig,
                       std::string& error) override;

private:
    std::string socketPath_;
};

// Deterministic mock MFi provider for host tests and dry-run compatibility rehearsals.
class MockMfiAuthProvider : public MfiAuthProvider {
public:
    explicit MockMfiAuthProvider(bool available = true);
    void setCertificate(const std::vector<uint8_t>& cert) { cert_ = cert; }
    bool probe(MfiDeviceInfo& info, std::string& error) override;
    bool readCertificate(std::vector<uint8_t>& outCert, std::string& error) override;
    bool signChallenge(const uint8_t* challenge, size_t challengeLen, std::vector<uint8_t>& outSig,
                       std::string& error) override;

private:
    bool available_;
    std::vector<uint8_t> cert_;
};

}  // namespace cp

#endif  // CP_ENTRYNAV_CORE_MFI_AUTH_HPP
