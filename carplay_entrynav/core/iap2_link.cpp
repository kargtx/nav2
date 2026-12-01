// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Apple iAP2 Link Layer framing and state machine.
#include "iap2_link.hpp"

namespace cp {

std::vector<uint8_t> encodeIap2Packet(const Iap2Packet& pkt) {
    const bool hasPayload = !pkt.payload.empty();
    const uint16_t totalLen = static_cast<uint16_t>(9 + (hasPayload ? (pkt.payload.size() + 1) : 0));
    std::vector<uint8_t> out;
    out.reserve(totalLen);
    out.push_back(0xFF);
    out.push_back(0x5A);
    out.push_back(static_cast<uint8_t>((totalLen >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(totalLen & 0xFF));
    out.push_back(pkt.control);
    out.push_back(pkt.seq);
    out.push_back(pkt.ack);
    out.push_back(pkt.sessionId);
    out.push_back(iap2Checksum(&out[0], 8));
    if (hasPayload) {
        out.insert(out.end(), pkt.payload.begin(), pkt.payload.end());
        out.push_back(iap2Checksum(&pkt.payload[0], pkt.payload.size()));
    }
    return out;
}

int decodeIap2Packet(const uint8_t* buf, size_t len, Iap2Packet& out) {
    if (!buf || len < 9) {
        return 0;
    }
    if (buf[0] != 0xFF || buf[1] != 0x5A) {
        return -1;
    }
    const uint16_t totalLen = static_cast<uint16_t>((static_cast<uint16_t>(buf[2]) << 8) | buf[3]);
    if (totalLen < 9 || totalLen > 16384) {
        return -1;
    }
    if (len < totalLen) {
        return 0;
    }
    if (iap2Checksum(buf, 9) != 0) {
        return -1;
    }
    out.control = buf[4];
    out.seq = buf[5];
    out.ack = buf[6];
    out.sessionId = buf[7];
    out.payload.clear();
    if (totalLen > 9) {
        if (totalLen == 10) {
            return -1;  // cannot have payload checksum without payload bytes
        }
        const size_t payloadLen = totalLen - 10;
        if (iap2Checksum(buf + 9, payloadLen + 1) != 0) {
            return -1;
        }
        out.payload.assign(buf + 9, buf + 9 + payloadLen);
    }
    return static_cast<int>(totalLen);
}

std::vector<uint8_t> buildIap2SynPayload(const Iap2LinkConfig& cfg) {
    std::vector<uint8_t> p;
    p.push_back(cfg.version);
    p.push_back(cfg.maxOutstandingPackets);
    p.push_back(static_cast<uint8_t>((cfg.maxPacketLength >> 8) & 0xFF));
    p.push_back(static_cast<uint8_t>(cfg.maxPacketLength & 0xFF));
    p.push_back(static_cast<uint8_t>((cfg.retransmitTimeoutMs >> 8) & 0xFF));
    p.push_back(static_cast<uint8_t>(cfg.retransmitTimeoutMs & 0xFF));
    p.push_back(static_cast<uint8_t>((cfg.cumulativeAckTimeoutMs >> 8) & 0xFF));
    p.push_back(static_cast<uint8_t>(cfg.cumulativeAckTimeoutMs & 0xFF));
    p.push_back(cfg.maxRetransmissions);
    p.push_back(cfg.maxCumulativeAcks);
    // Session 1: Control
    p.push_back(cfg.controlSessionId);
    p.push_back(kIap2SessionControl);
    p.push_back(1);  // version
    // Session 2: External Accessory (optional CarPlay EA / metadata channel)
    p.push_back(cfg.eaSessionId);
    p.push_back(kIap2SessionExternalAccessory);
    p.push_back(1);  // version
    return p;
}

Iap2Link::Iap2Link(const Iap2LinkConfig& cfg)
    : cfg_(cfg), state_(kDisconnected), txSeq_(1), rxSeq_(0), rxSeqValid_(false) {}

void Iap2Link::reset() {
    state_ = kDisconnected;
    txSeq_ = 1;
    rxSeq_ = 0;
    rxSeqValid_ = false;
    rxBuf_.clear();
}

std::vector<uint8_t> Iap2Link::startHandshake() {
    reset();
    Iap2Packet syn;
    syn.control = kIap2FlagSyn;
    syn.seq = txSeq_;
    syn.ack = 0;
    syn.sessionId = 0;
    syn.payload = buildIap2SynPayload(cfg_);
    state_ = kSynSent;
    return encodeIap2Packet(syn);
}

bool Iap2Link::feed(const uint8_t* data, size_t len, std::vector<std::vector<uint8_t> >& outResponses,
                    std::vector<std::pair<uint8_t, std::vector<uint8_t> > >& outPayloads) {
    if (data && len) {
        rxBuf_.insert(rxBuf_.end(), data, data + len);
    }
    while (!rxBuf_.empty()) {
        // Resynchronize to FF 5A if needed
        if (rxBuf_.size() >= 2 && (rxBuf_[0] != 0xFF || rxBuf_[1] != 0x5A)) {
            size_t syncAt = 1;
            while (syncAt + 1 < rxBuf_.size() && !(rxBuf_[syncAt] == 0xFF && rxBuf_[syncAt + 1] == 0x5A)) {
                ++syncAt;
            }
            rxBuf_.erase(rxBuf_.begin(), rxBuf_.begin() + syncAt);
            if (rxBuf_.size() < 9) {
                break;
            }
        }
        Iap2Packet pkt;
        const int consumed = decodeIap2Packet(&rxBuf_[0], rxBuf_.size(), pkt);
        if (consumed == 0) {
            break;
        }
        if (consumed < 0) {
            // Drop bad magic byte and try to resync; fail only on oversized bogus buffers
            rxBuf_.erase(rxBuf_.begin());
            if (rxBuf_.size() > 32768) {
                rxBuf_.clear();
                return false;
            }
            continue;
        }
        rxBuf_.erase(rxBuf_.begin(), rxBuf_.begin() + consumed);

        if (pkt.control & kIap2FlagRst) {
            state_ = kDisconnected;
            rxSeqValid_ = false;
            continue;
        }

        if (pkt.control & kIap2FlagSyn) {
            rxSeq_ = pkt.seq;
            rxSeqValid_ = true;
            Iap2Packet ack;
            ack.control = kIap2FlagAck;
            ack.seq = txSeq_;
            ack.ack = rxSeq_;
            ack.sessionId = 0;
            if (!(pkt.control & kIap2FlagAck)) {
                // Peer initiated SYN without ACK: reply with SYN+ACK
                ack.control |= kIap2FlagSyn;
                ack.payload = buildIap2SynPayload(cfg_);
                txSeq_ = static_cast<uint8_t>(txSeq_ + 1);
            } else {
                // Peer replied SYN+ACK to our SYN: advance txSeq_ past our SYN
                txSeq_ = static_cast<uint8_t>(txSeq_ + 1);
            }
            state_ = kSynchronized;
            outResponses.push_back(encodeIap2Packet(ack));
            continue;
        }

        if ((pkt.control & kIap2FlagAck) && !pkt.payload.empty()) {
            rxSeq_ = pkt.seq;
            rxSeqValid_ = true;
            state_ = kSynchronized;
            Iap2Packet ack;
            ack.control = kIap2FlagAck;
            ack.seq = txSeq_;
            ack.ack = rxSeq_;
            ack.sessionId = 0;
            outResponses.push_back(encodeIap2Packet(ack));
            outPayloads.push_back(std::make_pair(pkt.sessionId, pkt.payload));
        }
    }
    return true;
}

std::vector<uint8_t> Iap2Link::buildDataPacket(uint8_t sessionId, const std::vector<uint8_t>& payload) {
    Iap2Packet pkt;
    pkt.control = kIap2FlagAck;
    pkt.seq = txSeq_;
    txSeq_ = static_cast<uint8_t>(txSeq_ + 1);
    pkt.ack = rxSeqValid_ ? rxSeq_ : 0;
    pkt.sessionId = sessionId;
    pkt.payload = payload;
    return encodeIap2Packet(pkt);
}

}  // namespace cp
