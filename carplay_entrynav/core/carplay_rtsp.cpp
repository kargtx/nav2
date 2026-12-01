// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay AirPlay RTSP / HTTP control protocol server, Pair-Verify, and HAP encrypted framing.
#include "carplay_rtsp.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>

#include "carplay_hid.hpp"
#include "cp_crypto.hpp"

namespace cp {

namespace {

std::string toLower(const std::string& s) {
    std::string out = s;
    for (size_t i = 0; i < out.size(); ++i) {
        out[i] = static_cast<char>(tolower(static_cast<unsigned char>(out[i])));
    }
    return out;
}

std::string trim(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    size_t e = s.size();
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

bool parseOneRtspMessage(std::vector<uint8_t>& buf, RtspMessage& msg) {
    const char* raw = buf.empty() ? nullptr : reinterpret_cast<const char*>(&buf[0]);
    if (!raw) return false;
    const size_t n = buf.size();
    size_t hdrEnd = std::string::npos;
    for (size_t i = 0; i + 3 < n; ++i) {
        if (raw[i] == '\r' && raw[i + 1] == '\n' && raw[i + 2] == '\r' && raw[i + 3] == '\n') {
            hdrEnd = i + 4;
            break;
        }
    }
    if (hdrEnd == std::string::npos) {
        return false;
    }

    std::string hdrText(raw, hdrEnd);
    std::istringstream ss(hdrText);
    std::string startLine;
    if (!std::getline(ss, startLine)) {
        return false;
    }
    startLine = trim(startLine);
    std::istringstream sl(startLine);
    if (!(sl >> msg.method >> msg.uri >> msg.version)) {
        return false;
    }

    msg.headers.clear();
    std::string line;
    size_t contentLen = 0;
    while (std::getline(ss, line)) {
        line = trim(line);
        if (line.empty()) break;
        const size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        const std::string k = toLower(trim(line.substr(0, colon)));
        const std::string v = trim(line.substr(colon + 1));
        msg.headers[k] = v;
        if (k == "content-length") {
            contentLen = static_cast<size_t>(strtoul(v.c_str(), nullptr, 10));
        }
    }
    if (contentLen > 4u * 1024u * 1024u || n < hdrEnd + contentLen) {
        return false;
    }
    msg.body.assign(buf.begin() + hdrEnd, buf.begin() + hdrEnd + contentLen);
    buf.erase(buf.begin(), buf.begin() + hdrEnd + contentLen);
    return true;
}

std::string protoFor(const RtspMessage& req) {
    return req.version.rfind("HTTP/", 0) == 0 ? "HTTP/1.1" : "RTSP/1.0";
}

void copyCSeq(const RtspMessage& req, std::map<std::string, std::string>& h) {
    std::map<std::string, std::string>::const_iterator it = req.headers.find("cseq");
    if (it != req.headers.end()) {
        h["CSeq"] = it->second;
    }
}

}  // namespace

std::vector<uint8_t> formatRtspResponse(const std::string& proto, int status, const std::string& reason,
                                        const std::map<std::string, std::string>& headers,
                                        const std::vector<uint8_t>& body) {
    std::ostringstream ss;
    ss << proto << " " << status << " " << reason << "\r\n";
    for (std::map<std::string, std::string>::const_iterator it = headers.begin(); it != headers.end(); ++it) {
        ss << it->first << ": " << it->second << "\r\n";
    }
    ss << "Content-Length: " << body.size() << "\r\n\r\n";
    const std::string hdr = ss.str();
    std::vector<uint8_t> out(hdr.begin(), hdr.end());
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

PlistValue buildCarPlayInfoPlist(const CarPlayAccessoryConfig& cfg, const std::vector<uint8_t>& touchHidDesc,
                                 const std::vector<uint8_t>& knobHidDesc) {
    PlistValue root = PlistValue::makeDict();
    root.dictVal["deviceID"] = PlistValue::makeString(cfg.deviceId);
    root.dictVal["name"] = PlistValue::makeString(cfg.name);
    root.dictVal["model"] = PlistValue::makeString(cfg.model);
    root.dictVal["manufacturer"] = PlistValue::makeString(cfg.manufacturer);
    root.dictVal["firmwareVersion"] = PlistValue::makeString(cfg.firmwareVersion);
    root.dictVal["sourceVersion"] = PlistValue::makeString("220.68");
    root.dictVal["features"] = PlistValue::makeInt(0x1E5F);
    root.dictVal["statusFlags"] = PlistValue::makeInt(0x44);
    root.dictVal["rightHandDrive"] = PlistValue::makeBool(cfg.rightHandDrive);
    root.dictVal["nightMode"] = PlistValue::makeBool(cfg.nightMode);

    // Displays
    PlistValue disp = PlistValue::makeDict();
    disp.dictVal["uuid"] = PlistValue::makeString("e5f7a68d-6b0f-4f9e-9a4a-001122334455");
    disp.dictVal["widthPixels"] = PlistValue::makeInt(cfg.display.widthPixels);
    disp.dictVal["heightPixels"] = PlistValue::makeInt(cfg.display.heightPixels);
    disp.dictVal["widthPhysical"] = PlistValue::makeInt(cfg.display.widthPhysicalMm);
    disp.dictVal["heightPhysical"] = PlistValue::makeInt(cfg.display.heightPhysicalMm);
    disp.dictVal["maxFPS"] = PlistValue::makeInt(cfg.display.maxFps);
    disp.dictVal["features"] = PlistValue::makeInt(cfg.display.features);
    disp.dictVal["primaryInputDevice"] = PlistValue::makeInt(1);

    PlistValue displays = PlistValue::makeArray();
    displays.arrayVal.push_back(disp);
    root.dictVal["displays"] = displays;

    // Audio formats (main + alt, PCM 44.1kHz 16-bit stereo, matching EntryNav2 Dirana3 DSP)
    PlistValue audioFormats = PlistValue::makeArray();
    {
        PlistValue af = PlistValue::makeDict();
        af.dictVal["type"] = PlistValue::makeInt(100);
        af.dictVal["audioType"] = PlistValue::makeString("media");
        af.dictVal["sampleRate"] = PlistValue::makeInt(44100);
        af.dictVal["channels"] = PlistValue::makeInt(2);
        af.dictVal["bitsPerSample"] = PlistValue::makeInt(16);
        af.dictVal["audioInputFormats"] = PlistValue::makeInt(0x1000000);
        af.dictVal["audioOutputFormats"] = PlistValue::makeInt(0x1000000);
        audioFormats.arrayVal.push_back(af);
    }
    {
        PlistValue alt = PlistValue::makeDict();
        alt.dictVal["type"] = PlistValue::makeInt(100);
        alt.dictVal["audioType"] = PlistValue::makeString("alt");
        alt.dictVal["sampleRate"] = PlistValue::makeInt(44100);
        alt.dictVal["channels"] = PlistValue::makeInt(2);
        alt.dictVal["bitsPerSample"] = PlistValue::makeInt(16);
        alt.dictVal["audioOutputFormats"] = PlistValue::makeInt(0x1000000);
        audioFormats.arrayVal.push_back(alt);
    }
    root.dictVal["audioFormats"] = audioFormats;
    root.dictVal["macAddress"] = PlistValue::makeString(cfg.deviceId);

    // HID devices
    PlistValue hidList = PlistValue::makeArray();
    if (!touchHidDesc.empty()) {
        PlistValue h = PlistValue::makeDict();
        h.dictVal["hidProductID"] = PlistValue::makeInt(0x0001);
        h.dictVal["hidVendorID"] = PlistValue::makeInt(0x05AC);
        h.dictVal["hidDescriptor"] = PlistValue::makeData(touchHidDesc);
        h.dictVal["uuid"] = PlistValue::makeString("touch-entrynav2");
        hidList.arrayVal.push_back(h);
    }
    if (!knobHidDesc.empty()) {
        PlistValue h = PlistValue::makeDict();
        h.dictVal["hidProductID"] = PlistValue::makeInt(0x0002);
        h.dictVal["hidVendorID"] = PlistValue::makeInt(0x05AC);
        h.dictVal["hidDescriptor"] = PlistValue::makeData(knobHidDesc);
        h.dictVal["uuid"] = PlistValue::makeString("knob-entrynav2");
        hidList.arrayVal.push_back(h);
    }
    root.dictVal["hidDevices"] = hidList;

    // Modes
    PlistValue mode = PlistValue::makeDict();
    mode.dictVal["type"] = PlistValue::makeString("initial");
    mode.dictVal["resource"] = PlistValue::makeString("screen");
    mode.dictVal["appStateID"] = PlistValue::makeInt(1);
    PlistValue modes = PlistValue::makeArray();
    modes.arrayVal.push_back(mode);
    root.dictVal["modes"] = modes;

    return root;
}

CarPlayRtspServer::CarPlayRtspServer(const CarPlayAccessoryConfig& cfg, MfiAuthProvider& mfi)
    : cfg_(cfg),
      mfi_(mfi),
      encrypted_(false),
      recording_(false),
      txCounter_(0),
      rxCounter_(0),
      pairStage1Done_(false),
      sessionId_("1") {
    reset();
}

void CarPlayRtspServer::reset() {
    rxRaw_.clear();
    rxPlain_.clear();
    encrypted_ = false;
    recording_ = false;
    txCounter_ = 0;
    rxCounter_ = 0;
    pairStage1Done_ = false;
    memset(txKey_, 0, sizeof(txKey_));
    memset(rxKey_, 0, sizeof(rxKey_));
    memset(accSecret_, 0, sizeof(accSecret_));
    memset(accPublic_, 0, sizeof(accPublic_));
    memset(peerPublic_, 0, sizeof(peerPublic_));
    memset(sharedSecret_, 0, sizeof(sharedSecret_));
}

bool CarPlayRtspServer::tryDecryptFrames() {
    while (rxRaw_.size() >= 2) {
        const uint16_t plainLen = static_cast<uint16_t>(rxRaw_[0]) | (static_cast<uint16_t>(rxRaw_[1]) << 8);
        if (plainLen == 0) {
            return false;
        }
        const size_t frameTotal = 2u + plainLen + 16u;
        if (rxRaw_.size() < frameTotal) {
            break;
        }
        uint8_t nonce[12];
        makeHapNonce(rxCounter_, nonce);
        std::vector<uint8_t> pt;
        if (!chacha20Poly1305Decrypt(rxKey_, nonce, &rxRaw_[0], 2, &rxRaw_[2], plainLen + 16u, pt)) {
            return false;
        }
        ++rxCounter_;
        rxPlain_.insert(rxPlain_.end(), pt.begin(), pt.end());
        rxRaw_.erase(rxRaw_.begin(), rxRaw_.begin() + frameTotal);
    }
    return true;
}

void CarPlayRtspServer::encryptAndAppend(const std::vector<uint8_t>& plain, std::vector<uint8_t>& outBytes) {
    size_t off = 0;
    while (off < plain.size()) {
        const uint16_t chunk = static_cast<uint16_t>((plain.size() - off) > 1024 ? 1024 : (plain.size() - off));
        uint8_t lenLe[2] = {static_cast<uint8_t>(chunk & 0xFF), static_cast<uint8_t>((chunk >> 8) & 0xFF)};
        uint8_t nonce[12];
        makeHapNonce(txCounter_, nonce);
        std::vector<uint8_t> ctTag;
        chacha20Poly1305Encrypt(txKey_, nonce, lenLe, 2, &plain[off], chunk, ctTag);
        ++txCounter_;
        outBytes.push_back(lenLe[0]);
        outBytes.push_back(lenLe[1]);
        outBytes.insert(outBytes.end(), ctTag.begin(), ctTag.end());
        off += chunk;
    }
}

bool CarPlayRtspServer::feed(const uint8_t* data, size_t len, std::vector<uint8_t>& outBytes, RtspEvents& events) {
    if (data && len) {
        if (encrypted_) {
            rxRaw_.insert(rxRaw_.end(), data, data + len);
        } else {
            rxPlain_.insert(rxPlain_.end(), data, data + len);
        }
    }
    if (encrypted_ && !tryDecryptFrames()) {
        return false;
    }
    while (processNextPlaintextMessage(outBytes, events)) {
        if (encrypted_ && !rxRaw_.empty()) {
            if (!tryDecryptFrames()) {
                return false;
            }
        }
    }
    return true;
}

bool CarPlayRtspServer::processNextPlaintextMessage(std::vector<uint8_t>& outBytes, RtspEvents& events) {
    RtspMessage req;
    if (!parseOneRtspMessage(rxPlain_, req)) {
        return false;
    }
    std::vector<uint8_t> plainResp;
    bool enableEnc = false;
    const bool ok = handleMessage(req, plainResp, enableEnc, events);
    if (!ok) {
        std::map<std::string, std::string> h;
        copyCSeq(req, h);
        plainResp = formatRtspResponse(protoFor(req), 400, "Bad Request", h, std::vector<uint8_t>());
    }
    if (encrypted_) {
        encryptAndAppend(plainResp, outBytes);
    } else {
        outBytes.insert(outBytes.end(), plainResp.begin(), plainResp.end());
    }
    if (enableEnc) {
        encrypted_ = true;
        // Any remaining pipelined bytes in rxPlain_ move back to rxRaw_ if encrypted, or remain plaintext if none.
        if (!rxPlain_.empty()) {
            rxRaw_.insert(rxRaw_.end(), rxPlain_.begin(), rxPlain_.end());
            rxPlain_.clear();
        }
    }
    return true;
}

bool CarPlayRtspServer::handleMessage(const RtspMessage& req, std::vector<uint8_t>& outPlainResponse,
                                      bool& enableEncryptionAfter, RtspEvents& events) {
    enableEncryptionAfter = false;
    std::map<std::string, std::string> h;
    copyCSeq(req, h);

    if (req.method == "OPTIONS") {
        h["Public"] = "ANNOUNCE, SETUP, RECORD, PAUSE, FLUSH, TEARDOWN, OPTIONS, GET_PARAMETER, SET_PARAMETER, POST, GET";
        outPlainResponse = formatRtspResponse(protoFor(req), 200, "OK", h, std::vector<uint8_t>());
        return true;
    }
    if (req.method == "GET" && req.uri == "/info") {
        return handleInfo(req, outPlainResponse);
    }
    if (req.method == "POST" && req.uri == "/pair-setup") {
        return handlePairSetup(req, outPlainResponse);
    }
    if (req.method == "POST" && req.uri == "/pair-verify") {
        return handlePairVerify(req, outPlainResponse, enableEncryptionAfter, events);
    }
    if (req.method == "POST" && req.uri == "/fp-setup") {
        return handleFpSetup(req, outPlainResponse);
    }
    if (req.method == "SETUP") {
        return handleSetup(req, outPlainResponse, events);
    }
    if (req.method == "RECORD") {
        recording_ = true;
        events.recording = true;
        h["Audio-Latency"] = "0";
        outPlainResponse = formatRtspResponse(protoFor(req), 200, "OK", h, std::vector<uint8_t>());
        return true;
    }
    if (req.method == "FLUSH" || req.method == "PAUSE") {
        outPlainResponse = formatRtspResponse(protoFor(req), 200, "OK", h, std::vector<uint8_t>());
        return true;
    }
    if (req.method == "TEARDOWN") {
        recording_ = false;
        events.tornDown = true;
        outPlainResponse = formatRtspResponse(protoFor(req), 200, "OK", h, std::vector<uint8_t>());
        return true;
    }
    if (req.method == "GET_PARAMETER") {
        return handleGetParameter(req, outPlainResponse);
    }
    if (req.method == "SET_PARAMETER") {
        return handleSetParameter(req, outPlainResponse, events);
    }
    if (req.method == "POST" && req.uri == "/command") {
        return handleCommand(req, outPlainResponse, events);
    }
    if (req.method == "POST" && req.uri == "/feedback") {
        PlistValue resp = PlistValue::makeDict();
        PlistValue streams = PlistValue::makeArray();
        resp.dictVal["streams"] = streams;
        std::vector<uint8_t> body;
        encodeBinaryPlist(resp, body);
        h["Content-Type"] = "application/x-apple-binary-plist";
        outPlainResponse = formatRtspResponse(protoFor(req), 200, "OK", h, body);
        return true;
    }
    outPlainResponse = formatRtspResponse(protoFor(req), 200, "OK", h, std::vector<uint8_t>());
    return true;
}

bool CarPlayRtspServer::handleInfo(const RtspMessage& req, std::vector<uint8_t>& outResp) {
    const std::vector<uint8_t> touchDesc = buildCarPlayTouchHidDescriptor(
        static_cast<uint16_t>(cfg_.display.widthPixels - 1), static_cast<uint16_t>(cfg_.display.heightPixels - 1));
    const std::vector<uint8_t> knobDesc = buildCarPlayControllerHidDescriptor();
    const PlistValue info = buildCarPlayInfoPlist(cfg_, touchDesc, knobDesc);
    std::vector<uint8_t> body;
    if (!encodeBinaryPlist(info, body)) {
        return false;
    }
    std::map<std::string, std::string> h;
    copyCSeq(req, h);
    h["Content-Type"] = "application/x-apple-binary-plist";
    outResp = formatRtspResponse(protoFor(req), 200, "OK", h, body);
    return true;
}

bool CarPlayRtspServer::handlePairSetup(const RtspMessage& req, std::vector<uint8_t>& outResp) {
    std::map<uint8_t, std::vector<uint8_t> > tlv;
    if (!tlv8Decode(req.body.empty() ? nullptr : &req.body[0], req.body.size(), tlv)) {
        return false;
    }
    std::vector<TlvItem> reply;
    TlvItem st;
    st.tag = 0x06;  // kTLVType_State
    st.value.push_back(0x02);
    reply.push_back(st);

    std::vector<uint8_t> cert;
    std::string err;
    if (mfi_.readCertificate(cert, err) && !cert.empty()) {
        TlvItem proof;
        proof.tag = 0x05;  // kTLVType_Proof / MFi cert
        proof.value = cert;
        reply.push_back(proof);
    }
    std::map<std::string, std::string> h;
    copyCSeq(req, h);
    h["Content-Type"] = "application/octet-stream";
    outResp = formatRtspResponse(protoFor(req), 200, "OK", h, tlv8Encode(reply));
    return true;
}

bool CarPlayRtspServer::handlePairVerify(const RtspMessage& req, std::vector<uint8_t>& outResp,
                                         bool& enableEncryptionAfter, RtspEvents& events) {
    std::map<uint8_t, std::vector<uint8_t> > tlv;
    if (!tlv8Decode(req.body.empty() ? nullptr : &req.body[0], req.body.size(), tlv)) {
        return false;
    }
    const uint8_t state = (tlv.count(0x06) && !tlv[0x06].empty()) ? tlv[0x06][0] : 0;

    if (state == 0x01) {
        if (!tlv.count(0x03) || tlv[0x03].size() != 32) {
            return false;
        }
        memcpy(peerPublic_, &tlv[0x03][0], 32);
        if (!randomBytes(accSecret_, 32)) {
            return false;
        }
        x25519PublicKey(accSecret_, accPublic_);
        if (!x25519SharedSecret(accSecret_, peerPublic_, sharedSecret_)) {
            return false;
        }

        // Sign (accPublic || peerPublic) via MFi or session proof
        std::vector<uint8_t> sigInput;
        sigInput.insert(sigInput.end(), accPublic_, accPublic_ + 32);
        sigInput.insert(sigInput.end(), peerPublic_, peerPublic_ + 32);
        std::vector<uint8_t> mfiSig;
        std::string err;
        if (!mfi_.signChallenge(&sigInput[0], sigInput.size(), mfiSig, err)) {
            uint8_t digest[64];
            sha512(&sigInput[0], sigInput.size(), digest);
            mfiSig.assign(digest, digest + 64);
        }

        static const char kSalt[] = "Pair-Verify-Encrypt-Salt";
        static const char kInfo[] = "Pair-Verify-Encrypt-Info";
        uint8_t verifyKey[32];
        hkdfSha512(sharedSecret_, 32, reinterpret_cast<const uint8_t*>(kSalt), sizeof(kSalt) - 1,
                   reinterpret_cast<const uint8_t*>(kInfo), sizeof(kInfo) - 1, verifyKey, 32);

        std::vector<TlvItem> sub;
        {
            TlvItem id;
            id.tag = 0x01;
            id.value.assign(cfg_.deviceId.begin(), cfg_.deviceId.end());
            sub.push_back(id);
            TlvItem sig;
            sig.tag = 0x0A;
            sig.value = mfiSig;
            sub.push_back(sig);
        }
        const std::vector<uint8_t> subBytes = tlv8Encode(sub);
        uint8_t nonce[12] = {0, 0, 0, 0, 'P', 'V', '-', 'M', 's', 'g', '0', '2'};
        std::vector<uint8_t> encSub;
        chacha20Poly1305Encrypt(verifyKey, nonce, nullptr, 0, &subBytes[0], subBytes.size(), encSub);

        std::vector<TlvItem> reply;
        {
            TlvItem s;
            s.tag = 0x06;
            s.value.push_back(0x02);
            reply.push_back(s);
            TlvItem pk;
            pk.tag = 0x03;
            pk.value.assign(accPublic_, accPublic_ + 32);
            reply.push_back(pk);
            TlvItem ed;
            ed.tag = 0x05;
            ed.value = encSub;
            reply.push_back(ed);
        }
        pairStage1Done_ = true;
        std::map<std::string, std::string> h;
        copyCSeq(req, h);
        h["Content-Type"] = "application/octet-stream";
        outResp = formatRtspResponse(protoFor(req), 200, "OK", h, tlv8Encode(reply));
        return true;
    }

    if (state == 0x03 && pairStage1Done_) {
        static const char kCtrlSalt[] = "Control-Salt";
        static const char kReadInfo[] = "Control-Read-Encryption-Key";
        static const char kWriteInfo[] = "Control-Write-Encryption-Key";
        // Accessory writes with Read-Key (from controller's perspective) and reads with Write-Key
        hkdfSha512(sharedSecret_, 32, reinterpret_cast<const uint8_t*>(kCtrlSalt), sizeof(kCtrlSalt) - 1,
                   reinterpret_cast<const uint8_t*>(kReadInfo), sizeof(kReadInfo) - 1, txKey_, 32);
        hkdfSha512(sharedSecret_, 32, reinterpret_cast<const uint8_t*>(kCtrlSalt), sizeof(kCtrlSalt) - 1,
                   reinterpret_cast<const uint8_t*>(kWriteInfo), sizeof(kWriteInfo) - 1, rxKey_, 32);
        txCounter_ = 0;
        rxCounter_ = 0;
        enableEncryptionAfter = true;
        events.pairVerified = true;

        std::vector<TlvItem> reply;
        TlvItem s;
        s.tag = 0x06;
        s.value.push_back(0x04);
        reply.push_back(s);

        std::map<std::string, std::string> h;
        copyCSeq(req, h);
        h["Content-Type"] = "application/octet-stream";
        outResp = formatRtspResponse(protoFor(req), 200, "OK", h, tlv8Encode(reply));
        return true;
    }
    return false;
}

bool CarPlayRtspServer::handleFpSetup(const RtspMessage& req, std::vector<uint8_t>& outResp) {
    // FairPlay SAP M1/M2 response placeholder (wired CarPlay over USB NCM does not require FairPlay audio encryption
    // when audioType="media" unencrypted PCM is negotiated, but responding 200 cleanly completes older iOS probes).
    std::vector<uint8_t> body;
    if (req.body.size() >= 16 && req.body[0] == 0x46 && req.body[1] == 0x50 && req.body[2] == 0x4C &&
        req.body[3] == 0x59) {
        body = req.body;
    }
    std::map<std::string, std::string> h;
    copyCSeq(req, h);
    h["Content-Type"] = "application/octet-stream";
    outResp = formatRtspResponse(protoFor(req), 200, "OK", h, body);
    return true;
}

bool CarPlayRtspServer::handleSetup(const RtspMessage& req, std::vector<uint8_t>& outResp, RtspEvents& events) {
    PlistValue inPlist;
    if (!req.body.empty()) {
        decodeBinaryPlist(&req.body[0], req.body.size(), inPlist);
    }

    PlistValue resp = PlistValue::makeDict();
    resp.dictVal["eventPort"] = PlistValue::makeInt(cfg_.eventPort);
    resp.dictVal["timingPort"] = PlistValue::makeInt(cfg_.timingPort);

    const PlistValue* inStreams = inPlist.get("streams");
    if (inStreams && inStreams->type == PlistValue::kArray) {
        PlistValue outStreams = PlistValue::makeArray();
        for (size_t i = 0; i < inStreams->arrayVal.size(); ++i) {
            const PlistValue& s = inStreams->arrayVal[i];
            const int64_t type = s.getInt("type", -1);
            PlistValue rs = PlistValue::makeDict();
            rs.dictVal["type"] = PlistValue::makeInt(type);
            if (type == 110) {  // Screen video (TCP)
                rs.dictVal["dataPort"] = PlistValue::makeInt(cfg_.videoPort);
                events.videoRequested = true;
            } else if (type == 96 || type == 100 || type == 102) {  // Audio
                const std::string audioType = s.getString("audioType", "media");
                if (audioType == "input" || audioType == "mic") {
                    rs.dictVal["dataPort"] = PlistValue::makeInt(cfg_.mainAudioPort);
                    events.micRequested = true;
                } else if (audioType == "alt" || audioType == "navigation") {
                    rs.dictVal["dataPort"] = PlistValue::makeInt(cfg_.altAudioPort);
                    events.altAudioRequested = true;
                } else {
                    rs.dictVal["dataPort"] = PlistValue::makeInt(cfg_.mainAudioPort);
                    events.mainAudioRequested = true;
                }
            }
            outStreams.arrayVal.push_back(rs);
        }
        resp.dictVal["streams"] = outStreams;
    }
    events.setupCompleted = true;

    std::vector<uint8_t> body;
    encodeBinaryPlist(resp, body);
    std::map<std::string, std::string> h;
    copyCSeq(req, h);
    h["Session"] = sessionId_;
    h["Content-Type"] = "application/x-apple-binary-plist";
    outResp = formatRtspResponse(protoFor(req), 200, "OK", h, body);
    return true;
}

bool CarPlayRtspServer::handleGetParameter(const RtspMessage& req, std::vector<uint8_t>& outResp) {
    std::string bodyStr;
    if (!req.body.empty()) {
        std::string reqTxt(reinterpret_cast<const char*>(&req.body[0]), req.body.size());
        if (reqTxt.find("volume") != std::string::npos) {
            bodyStr += "volume: 0.000000\r\n";
        }
    }
    std::vector<uint8_t> body(bodyStr.begin(), bodyStr.end());
    std::map<std::string, std::string> h;
    copyCSeq(req, h);
    if (!body.empty()) h["Content-Type"] = "text/parameters";
    outResp = formatRtspResponse(protoFor(req), 200, "OK", h, body);
    return true;
}

bool CarPlayRtspServer::handleSetParameter(const RtspMessage& req, std::vector<uint8_t>& outResp, RtspEvents& events) {
    if (!req.body.empty()) {
        PlistValue p;
        if (decodeBinaryPlist(&req.body[0], req.body.size(), p)) {
            if (const PlistValue* nm = p.get("nightMode")) {
                if (nm->type == PlistValue::kBool) {
                    events.nightModeChanged = true;
                    events.nightModeValue = nm->boolVal;
                }
            }
        }
    }
    std::map<std::string, std::string> h;
    copyCSeq(req, h);
    outResp = formatRtspResponse(protoFor(req), 200, "OK", h, std::vector<uint8_t>());
    return true;
}

bool CarPlayRtspServer::handleCommand(const RtspMessage& req, std::vector<uint8_t>& outResp, RtspEvents& events) {
    if (!req.body.empty()) {
        PlistValue p;
        if (decodeBinaryPlist(&req.body[0], req.body.size(), p)) {
            events.lastCommand = p.getString("type");
        }
    }
    std::map<std::string, std::string> h;
    copyCSeq(req, h);
    outResp = formatRtspResponse(protoFor(req), 200, "OK", h, std::vector<uint8_t>());
    return true;
}

bool handleAirPlayTimingPacket(const uint8_t* req, size_t len, uint64_t nowNtp64, uint8_t resp[32]) {
    if (!req || !resp || len < 32) {
        return false;
    }
    if ((req[1] & 0x7F) != 0x52) {
        return false;
    }
    memset(resp, 0, 32);
    resp[0] = 0x80;
    resp[1] = 0xD3;  // Marker=1, PT=0x53 (Timing Response)
    resp[2] = req[2];
    resp[3] = req[3];
    // Copy client's transmit timestamp (bytes 24..31) into reference timestamp (bytes 8..15)
    memcpy(resp + 8, req + 24, 8);
    // Write receive & transmit timestamps (big-endian 64-bit NTP)
    for (int i = 0; i < 8; ++i) {
        const uint8_t b = static_cast<uint8_t>((nowNtp64 >> ((7 - i) * 8)) & 0xFF);
        resp[16 + i] = b;
        resp[24 + i] = b;
    }
    return true;
}

bool CarPlayRtspServer::buildCommand(const std::string& commandName, const PlistValue& params,
                                     std::vector<uint8_t>& outBytes) {
    PlistValue cmd = PlistValue::makeDict();
    cmd.dictVal["type"] = PlistValue::makeString(commandName);
    if (params.type == PlistValue::kDict && !params.dictVal.empty()) {
        cmd.dictVal["params"] = params;
    }
    std::vector<uint8_t> body;
    if (!encodeBinaryPlist(cmd, body)) {
        return false;
    }
    std::ostringstream ss;
    ss << "POST /command RTSP/1.0\r\n"
       << "CSeq: 1\r\n"
       << "Content-Type: application/x-apple-binary-plist\r\n"
       << "Content-Length: " << body.size() << "\r\n\r\n";
    const std::string hdr = ss.str();
    std::vector<uint8_t> plain(hdr.begin(), hdr.end());
    plain.insert(plain.end(), body.begin(), body.end());
    if (encrypted_) {
        encryptAndAppend(plain, outBytes);
    } else {
        outBytes.insert(outBytes.end(), plain.begin(), plain.end());
    }
    return true;
}

}  // namespace cp
