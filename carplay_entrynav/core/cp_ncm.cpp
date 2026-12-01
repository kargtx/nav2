// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CDC NCM 1.0 NTB16 framing/deframing.
#include "cp_ncm.hpp"

#include <cstring>

namespace cp {

namespace {

inline void putLe16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
}

inline uint16_t getLe16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

const uint32_t kNth16Sig = 0x484D434E;  // "NCMH" little-endian
const uint32_t kNdp16Sig0 = 0x304D434E; // "NCM0" little-endian

}  // namespace

void encodeNtb16(const uint8_t* frame, size_t len, uint16_t seq, std::vector<uint8_t>& outNtb) {
    outNtb.clear();
    if (!frame || len == 0) return;
    // NTH16 (12 bytes) + 4-byte align + frame + NDP16 (16 bytes: 8 header + 1 entry + null entry)
    const size_t dataOffset = 16;  // 4-byte aligned after NTH16(12)
    const size_t ndpOffset = (dataOffset + len + 3) & ~static_cast<size_t>(3);
    const size_t totalLen = ndpOffset + 16;

    outNtb.assign(totalLen, 0);
    // NTH16
    outNtb[0] = 'N';
    outNtb[1] = 'C';
    outNtb[2] = 'M';
    outNtb[3] = 'H';
    putLe16(&outNtb[4], 12);  // wHeaderLength
    putLe16(&outNtb[6], seq);
    putLe16(&outNtb[8], static_cast<uint16_t>(totalLen));
    putLe16(&outNtb[10], static_cast<uint16_t>(ndpOffset));

    memcpy(&outNtb[dataOffset], frame, len);

    // NDP16
    outNtb[ndpOffset + 0] = 'N';
    outNtb[ndpOffset + 1] = 'C';
    outNtb[ndpOffset + 2] = 'M';
    outNtb[ndpOffset + 3] = '0';
    putLe16(&outNtb[ndpOffset + 4], 16);  // wLength
    putLe16(&outNtb[ndpOffset + 6], 0);   // wNextNdpIndex
    putLe16(&outNtb[ndpOffset + 8], static_cast<uint16_t>(dataOffset));
    putLe16(&outNtb[ndpOffset + 10], static_cast<uint16_t>(len));
    // terminating 0, 0 already zeroed
}

bool decodeNtb16(const uint8_t* ntb, size_t len, std::vector<std::vector<uint8_t> >& outFrames) {
    outFrames.clear();
    if (!ntb || len < 12) return false;
    if (ntb[0] != 'N' || ntb[1] != 'C' || ntb[2] != 'M' || ntb[3] != 'H') {
        return false;
    }
    (void)kNth16Sig;
    (void)kNdp16Sig0;
    const uint16_t hdrLen = getLe16(ntb + 4);
    const uint16_t blockLen = getLe16(ntb + 8);
    uint16_t ndpIndex = getLe16(ntb + 10);
    if (hdrLen < 12 || blockLen > len) return false;

    int guard = 0;
    while (ndpIndex != 0 && static_cast<size_t>(ndpIndex) + 8 <= blockLen && guard++ < 16) {
        const uint8_t* ndp = ntb + ndpIndex;
        if (ndp[0] != 'N' || ndp[1] != 'C' || ndp[2] != 'M') break;
        const uint16_t ndpLen = getLe16(ndp + 4);
        const uint16_t nextNdp = getLe16(ndp + 6);
        if (ndpLen < 12 || static_cast<size_t>(ndpIndex) + ndpLen > blockLen) break;

        for (size_t off = 8; off + 4 <= ndpLen; off += 4) {
            const uint16_t dgramIdx = getLe16(ndp + off);
            const uint16_t dgramLen = getLe16(ndp + off + 2);
            if (dgramIdx == 0 && dgramLen == 0) break;
            if (dgramLen >= 14 && static_cast<size_t>(dgramIdx) + dgramLen <= blockLen) {
                outFrames.push_back(std::vector<uint8_t>(ntb + dgramIdx, ntb + dgramIdx + dgramLen));
            }
        }
        ndpIndex = nextNdp;
    }
    return true;
}

}  // namespace cp
