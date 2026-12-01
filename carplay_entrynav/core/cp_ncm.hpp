// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CDC NCM 1.0 NTB16 framing/deframing for userspace USB NCM -> TAP bridge.
#ifndef CP_ENTRYNAV_CORE_NCM_HPP
#define CP_ENTRYNAV_CORE_NCM_HPP

#include <stddef.h>
#include <stdint.h>

#include <vector>

namespace cp {

// Packs one Ethernet frame (dst MAC + src MAC + ethertype + payload) into a CDC NCM NTB16 block.
void encodeNtb16(const uint8_t* frame, size_t len, uint16_t seq, std::vector<uint8_t>& outNtb);

// Extracts all Ethernet frames contained in a CDC NCM NTB16 block. Returns false on invalid NTH16 header.
bool decodeNtb16(const uint8_t* ntb, size_t len, std::vector<std::vector<uint8_t> >& outFrames);

}  // namespace cp

#endif  // CP_ENTRYNAV_CORE_NCM_HPP
