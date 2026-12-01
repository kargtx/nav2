// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Apple iAP2 Link Layer (FF 5A packet framing, checksums, SYN/ACK/DATA state machine).
#ifndef CP_ENTRYNAV_CORE_IAP2_LINK_HPP
#define CP_ENTRYNAV_CORE_IAP2_LINK_HPP

#include <stddef.h>
#include <stdint.h>

#include <vector>

namespace cp {

// iAP2 Link Packet Control Flags
const uint8_t kIap2FlagSyn = 0x80;
const uint8_t kIap2FlagAck = 0x40;
const uint8_t kIap2FlagEak = 0x20;
const uint8_t kIap2FlagRst = 0x10;
const uint8_t kIap2FlagSlp = 0x08;

// iAP2 Session Types
const uint8_t kIap2SessionControl = 0x00;
const uint8_t kIap2SessionFileTransfer = 0x01;
const uint8_t kIap2SessionExternalAccessory = 0x02;

struct Iap2LinkConfig {
    uint8_t version;
    uint8_t maxOutstandingPackets;
    uint16_t maxPacketLength;
    uint16_t retransmitTimeoutMs;
    uint16_t cumulativeAckTimeoutMs;
    uint8_t maxRetransmissions;
    uint8_t maxCumulativeAcks;
    uint8_t controlSessionId;
    uint8_t eaSessionId;
    Iap2LinkConfig()
        : version(1),
          maxOutstandingPackets(1),
          maxPacketLength(4096),
          retransmitTimeoutMs(1500),
          cumulativeAckTimeoutMs(100),
          maxRetransmissions(10),
          maxCumulativeAcks(3),
          controlSessionId(0x0A),
          eaSessionId(0x0B) {}
};

struct Iap2Packet {
    uint8_t control;
    uint8_t seq;
    uint8_t ack;
    uint8_t sessionId;
    std::vector<uint8_t> payload;
    Iap2Packet() : control(0), seq(0), ack(0), sessionId(0) {}
};

// Two's complement 8-bit checksum (sum of bytes modulo 256 == 0).
inline uint8_t iap2Checksum(const uint8_t* data, size_t len) {
    uint8_t sum = 0;
    for (size_t i = 0; i < len; ++i) {
        sum = static_cast<uint8_t>(sum + data[i]);
    }
    return static_cast<uint8_t>(0 - sum);
}

// Encodes one iAP2 link packet (header + header checksum, plus optional payload + payload checksum).
std::vector<uint8_t> encodeIap2Packet(const Iap2Packet& pkt);

// Parses one iAP2 link packet from buf[0..len). Returns consumed byte count (> 0), 0 if incomplete, -1 if corrupt.
int decodeIap2Packet(const uint8_t* buf, size_t len, Iap2Packet& out);

// Builds the accessory's SYN negotiation payload (version, limits, control & EA session declarations).
std::vector<uint8_t> buildIap2SynPayload(const Iap2LinkConfig& cfg);

// Stateful iAP2 link layer machine: handles SYN/ACK handshake, sequence numbers, and dispatches incoming session
// payloads.
class Iap2Link {
public:
    enum State { kDisconnected = 0, kSynSent, kSynchronized };

    explicit Iap2Link(const Iap2LinkConfig& cfg = Iap2LinkConfig());

    void reset();
    State state() const { return state_; }
    uint8_t controlSessionId() const { return cfg_.controlSessionId; }
    uint8_t eaSessionId() const { return cfg_.eaSessionId; }

    // Produces the initial SYN packet to send to the iPhone when USB/HID opens.
    std::vector<uint8_t> startHandshake();

    // Feeds raw incoming bytes from USB (re-assembles split packets). Outputs:
    //   outResponses: link-level responses (SYN+ACK or ACK) to send back immediately
    //   outPayloads:  decoded (sessionId, payload) pairs ready for Iap2SessionHandler
    // Returns false if an unrecoverable framing error occurred.
    bool feed(const uint8_t* data, size_t len, std::vector<std::vector<uint8_t> >& outResponses,
              std::vector<std::pair<uint8_t, std::vector<uint8_t> > >& outPayloads);

    // Wraps a control or EA session payload into a numbered iAP2 ACK+DATA link packet.
    std::vector<uint8_t> buildDataPacket(uint8_t sessionId, const std::vector<uint8_t>& payload);

private:
    Iap2LinkConfig cfg_;
    State state_;
    uint8_t txSeq_;
    uint8_t rxSeq_;
    bool rxSeqValid_;
    std::vector<uint8_t> rxBuf_;
};

}  // namespace cp

#endif  // CP_ENTRYNAV_CORE_IAP2_LINK_HPP
