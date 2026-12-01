// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Apple Binary Property List (bplist00) & XML Plist codec.
#include "cp_plist.hpp"

#include <cstdio>
#include <cstring>
#include <sstream>

namespace cp {

namespace {

const size_t kMaxDepth = 32;
const size_t kMaxObjects = 4096;

void writeBeU16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
}

void writeBeU32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
}

void writeBeU64(std::vector<uint8_t>& out, uint64_t v) {
    for (int i = 7; i >= 0; --i) {
        out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
    }
}

bool readBeUint(const uint8_t* p, size_t bytes, uint64_t& out) {
    if (bytes == 0 || bytes > 8) {
        return false;
    }
    uint64_t v = 0;
    for (size_t i = 0; i < bytes; ++i) {
        v = (v << 8) | p[i];
    }
    out = v;
    return true;
}

void writeSizedHeader(std::vector<uint8_t>& out, uint8_t markerHigh, size_t count) {
    if (count < 15) {
        out.push_back(static_cast<uint8_t>(markerHigh | count));
    } else {
        out.push_back(static_cast<uint8_t>(markerHigh | 0x0F));
        if (count <= 0xFF) {
            out.push_back(0x10);
            out.push_back(static_cast<uint8_t>(count));
        } else if (count <= 0xFFFF) {
            out.push_back(0x11);
            writeBeU16(out, static_cast<uint16_t>(count));
        } else {
            out.push_back(0x12);
            writeBeU32(out, static_cast<uint32_t>(count));
        }
    }
}

struct FlatObject {
    const PlistValue* val;
    std::string keyStr;
    bool isKey;
    std::vector<uint32_t> childIndices;  // For array: elements; for dict: N keys then N vals
};

bool flatten(const PlistValue& v, std::vector<FlatObject>& objs, uint32_t& outIdx, size_t depth) {
    if (depth > kMaxDepth || objs.size() >= kMaxObjects) {
        return false;
    }
    FlatObject obj;
    obj.val = &v;
    obj.isKey = false;
    if (v.type == PlistValue::kArray) {
        for (size_t i = 0; i < v.arrayVal.size(); ++i) {
            uint32_t cidx = 0;
            if (!flatten(v.arrayVal[i], objs, cidx, depth + 1)) {
                return false;
            }
            obj.childIndices.push_back(cidx);
        }
    } else if (v.type == PlistValue::kDict) {
        std::vector<uint32_t> keys;
        std::vector<uint32_t> vals;
        for (std::map<std::string, PlistValue>::const_iterator it = v.dictVal.begin(); it != v.dictVal.end(); ++it) {
            if (objs.size() >= kMaxObjects) {
                return false;
            }
            FlatObject kobj;
            kobj.val = nullptr;
            kobj.keyStr = it->first;
            kobj.isKey = true;
            uint32_t kidx = static_cast<uint32_t>(objs.size());
            objs.push_back(kobj);
            keys.push_back(kidx);

            uint32_t vidx = 0;
            if (!flatten(it->second, objs, vidx, depth + 1)) {
                return false;
            }
            vals.push_back(vidx);
        }
        obj.childIndices.insert(obj.childIndices.end(), keys.begin(), keys.end());
        obj.childIndices.insert(obj.childIndices.end(), vals.begin(), vals.end());
    }
    outIdx = static_cast<uint32_t>(objs.size());
    objs.push_back(obj);
    return true;
}

void writeObjRef(std::vector<uint8_t>& out, uint32_t idx, uint8_t refSize) {
    if (refSize == 1) {
        out.push_back(static_cast<uint8_t>(idx));
    } else if (refSize == 2) {
        writeBeU16(out, static_cast<uint16_t>(idx));
    } else {
        writeBeU32(out, idx);
    }
}

bool isAscii(const std::string& s) {
    for (size_t i = 0; i < s.size(); ++i) {
        if (static_cast<unsigned char>(s[i]) >= 0x80) {
            return false;
        }
    }
    return true;
}

bool decodeObject(const uint8_t* data, size_t len, size_t offsetTableOffset, uint64_t numObjects,
                  uint8_t offsetIntSize, uint8_t refSize, uint64_t objIdx, PlistValue& out, size_t depth) {
    if (depth > kMaxDepth || objIdx >= numObjects) {
        return false;
    }
    const size_t offPos = offsetTableOffset + static_cast<size_t>(objIdx) * offsetIntSize;
    if (offPos + offsetIntSize > len) {
        return false;
    }
    uint64_t objOff64 = 0;
    if (!readBeUint(data + offPos, offsetIntSize, objOff64) || objOff64 >= offsetTableOffset) {
        return false;
    }
    size_t pos = static_cast<size_t>(objOff64);
    const uint8_t marker = data[pos++];
    const uint8_t high = marker & 0xF0;
    uint64_t count = marker & 0x0F;

    auto readLengthIfExtended = [&](uint64_t& c) -> bool {
        if (c != 0x0F) {
            return true;
        }
        if (pos >= offsetTableOffset) {
            return false;
        }
        const uint8_t intMarker = data[pos++];
        if ((intMarker & 0xF0) != 0x10) {
            return false;
        }
        const size_t nbytes = static_cast<size_t>(1u) << (intMarker & 0x0F);
        if (nbytes > 8 || pos + nbytes > offsetTableOffset) {
            return false;
        }
        if (!readBeUint(data + pos, nbytes, c)) {
            return false;
        }
        pos += nbytes;
        return true;
    };

    if (high == 0x00) {
        if (marker == 0x00) {
            out = PlistValue();
            return true;
        } else if (marker == 0x08) {
            out = PlistValue::makeBool(false);
            return true;
        } else if (marker == 0x09) {
            out = PlistValue::makeBool(true);
            return true;
        }
        return false;
    }
    if (high == 0x10) {
        const size_t nbytes = static_cast<size_t>(1u) << (marker & 0x0F);
        if (nbytes > 8 || pos + nbytes > offsetTableOffset) {
            return false;
        }
        uint64_t uv = 0;
        if (!readBeUint(data + pos, nbytes, uv)) {
            return false;
        }
        out = PlistValue::makeInt(static_cast<int64_t>(uv));
        return true;
    }
    if (high == 0x20) {
        const size_t nbytes = static_cast<size_t>(1u) << (marker & 0x0F);
        if ((nbytes != 4 && nbytes != 8) || pos + nbytes > offsetTableOffset) {
            return false;
        }
        uint64_t uv = 0;
        if (!readBeUint(data + pos, nbytes, uv)) {
            return false;
        }
        double dv = 0.0;
        if (nbytes == 4) {
            uint32_t u32 = static_cast<uint32_t>(uv);
            float f = 0.0f;
            memcpy(&f, &u32, sizeof(f));
            dv = static_cast<double>(f);
        } else {
            memcpy(&dv, &uv, sizeof(dv));
        }
        out = PlistValue::makeReal(dv);
        return true;
    }
    if (high == 0x40) {  // Data
        if (!readLengthIfExtended(count) || count > offsetTableOffset - pos) {
            return false;
        }
        out = PlistValue::makeData(data + pos, static_cast<size_t>(count));
        return true;
    }
    if (high == 0x50) {  // ASCII string
        if (!readLengthIfExtended(count) || count > offsetTableOffset - pos) {
            return false;
        }
        out = PlistValue::makeString(std::string(reinterpret_cast<const char*>(data + pos), static_cast<size_t>(count)));
        return true;
    }
    if (high == 0x60) {  // UTF-16BE string -> UTF-8 (BMP)
        if (!readLengthIfExtended(count) || count > (offsetTableOffset - pos) / 2) {
            return false;
        }
        std::string utf8;
        for (size_t i = 0; i < static_cast<size_t>(count); ++i) {
            uint16_t ch = static_cast<uint16_t>((data[pos + i * 2] << 8) | data[pos + i * 2 + 1]);
            if (ch < 0x80) {
                utf8.push_back(static_cast<char>(ch));
            } else if (ch < 0x800) {
                utf8.push_back(static_cast<char>(0xC0 | (ch >> 6)));
                utf8.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
            } else {
                utf8.push_back(static_cast<char>(0xE0 | (ch >> 12)));
                utf8.push_back(static_cast<char>(0x80 | ((ch >> 6) & 0x3F)));
                utf8.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
            }
        }
        out = PlistValue::makeString(utf8);
        return true;
    }
    if (high == 0xA0) {  // Array
        if (!readLengthIfExtended(count) || count > (offsetTableOffset - pos) / refSize) {
            return false;
        }
        out = PlistValue::makeArray();
        out.arrayVal.reserve(static_cast<size_t>(count));
        for (size_t i = 0; i < static_cast<size_t>(count); ++i) {
            uint64_t ref = 0;
            if (!readBeUint(data + pos + i * refSize, refSize, ref)) {
                return false;
            }
            PlistValue child;
            if (!decodeObject(data, len, offsetTableOffset, numObjects, offsetIntSize, refSize, ref, child, depth + 1)) {
                return false;
            }
            out.arrayVal.push_back(child);
        }
        return true;
    }
    if (high == 0xD0) {  // Dict
        if (!readLengthIfExtended(count) || count > (offsetTableOffset - pos) / (2 * refSize)) {
            return false;
        }
        out = PlistValue::makeDict();
        const size_t n = static_cast<size_t>(count);
        for (size_t i = 0; i < n; ++i) {
            uint64_t kref = 0, vref = 0;
            if (!readBeUint(data + pos + i * refSize, refSize, kref) ||
                !readBeUint(data + pos + (n + i) * refSize, refSize, vref)) {
                return false;
            }
            PlistValue k, v;
            if (!decodeObject(data, len, offsetTableOffset, numObjects, offsetIntSize, refSize, kref, k, depth + 1) ||
                k.type != PlistValue::kString ||
                !decodeObject(data, len, offsetTableOffset, numObjects, offsetIntSize, refSize, vref, v, depth + 1)) {
                return false;
            }
            out.dictVal[k.strVal] = v;
        }
        return true;
    }
    return false;
}

std::string xmlEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        switch (s[i]) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            default: out.push_back(s[i]); break;
        }
    }
    return out;
}

std::string base64Encode(const std::vector<uint8_t>& d) {
    static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < d.size(); i += 3) {
        uint32_t b = static_cast<uint32_t>(d[i]) << 16;
        if (i + 1 < d.size()) b |= static_cast<uint32_t>(d[i + 1]) << 8;
        if (i + 2 < d.size()) b |= static_cast<uint32_t>(d[i + 2]);
        out.push_back(kB64[(b >> 18) & 0x3F]);
        out.push_back(kB64[(b >> 12) & 0x3F]);
        out.push_back(i + 1 < d.size() ? kB64[(b >> 6) & 0x3F] : '=');
        out.push_back(i + 2 < d.size() ? kB64[b & 0x3F] : '=');
    }
    return out;
}

void writeXmlValue(const PlistValue& v, std::ostringstream& ss, int indent) {
    std::string pad(static_cast<size_t>(indent * 2), ' ');
    switch (v.type) {
        case PlistValue::kBool:
            ss << pad << (v.boolVal ? "<true/>\n" : "<false/>\n");
            break;
        case PlistValue::kInt:
            ss << pad << "<integer>" << v.intVal << "</integer>\n";
            break;
        case PlistValue::kReal:
            ss << pad << "<real>" << v.realVal << "</real>\n";
            break;
        case PlistValue::kString:
            ss << pad << "<string>" << xmlEscape(v.strVal) << "</string>\n";
            break;
        case PlistValue::kData:
            ss << pad << "<data>" << base64Encode(v.dataVal) << "</data>\n";
            break;
        case PlistValue::kArray:
            ss << pad << "<array>\n";
            for (size_t i = 0; i < v.arrayVal.size(); ++i) {
                writeXmlValue(v.arrayVal[i], ss, indent + 1);
            }
            ss << pad << "</array>\n";
            break;
        case PlistValue::kDict:
            ss << pad << "<dict>\n";
            for (std::map<std::string, PlistValue>::const_iterator it = v.dictVal.begin(); it != v.dictVal.end(); ++it) {
                ss << pad << "  <key>" << xmlEscape(it->first) << "</key>\n";
                writeXmlValue(it->second, ss, indent + 1);
            }
            ss << pad << "</dict>\n";
            break;
        default:
            ss << pad << "<string/>\n";
            break;
    }
}

}  // namespace

bool encodeBinaryPlist(const PlistValue& root, std::vector<uint8_t>& out) {
    out.clear();
    std::vector<FlatObject> objs;
    uint32_t rootIdx = 0;
    if (!flatten(root, objs, rootIdx, 0)) {
        return false;
    }

    const uint8_t refSize = objs.size() <= 0xFF ? 1 : (objs.size() <= 0xFFFF ? 2 : 4);
    static const char kMagic[8] = {'b', 'p', 'l', 'i', 's', 't', '0', '0'};
    out.insert(out.end(), kMagic, kMagic + 8);

    std::vector<uint64_t> offsets(objs.size(), 0);
    for (size_t i = 0; i < objs.size(); ++i) {
        offsets[i] = out.size();
        const FlatObject& fo = objs[i];
        if (fo.isKey) {
            writeSizedHeader(out, 0x50, fo.keyStr.size());
            out.insert(out.end(), fo.keyStr.begin(), fo.keyStr.end());
            continue;
        }
        const PlistValue& v = *fo.val;
        switch (v.type) {
            case PlistValue::kNull:
                out.push_back(0x00);
                break;
            case PlistValue::kBool:
                out.push_back(v.boolVal ? 0x09 : 0x08);
                break;
            case PlistValue::kInt: {
                if (v.intVal >= 0 && v.intVal <= 0xFF) {
                    out.push_back(0x10);
                    out.push_back(static_cast<uint8_t>(v.intVal));
                } else if (v.intVal >= 0 && v.intVal <= 0xFFFF) {
                    out.push_back(0x11);
                    writeBeU16(out, static_cast<uint16_t>(v.intVal));
                } else if (v.intVal >= 0 && v.intVal <= 0xFFFFFFFFLL) {
                    out.push_back(0x12);
                    writeBeU32(out, static_cast<uint32_t>(v.intVal));
                } else {
                    out.push_back(0x13);
                    writeBeU64(out, static_cast<uint64_t>(v.intVal));
                }
                break;
            }
            case PlistValue::kReal: {
                out.push_back(0x23);
                uint64_t bits = 0;
                memcpy(&bits, &v.realVal, sizeof(bits));
                writeBeU64(out, bits);
                break;
            }
            case PlistValue::kString:
                if (isAscii(v.strVal)) {
                    writeSizedHeader(out, 0x50, v.strVal.size());
                    out.insert(out.end(), v.strVal.begin(), v.strVal.end());
                } else {
                    // Fallback ASCII-safe UTF-16BE expansion for BMP codepoints
                    std::vector<uint16_t> u16;
                    for (size_t j = 0; j < v.strVal.size();) {
                        uint8_t b = static_cast<uint8_t>(v.strVal[j]);
                        uint16_t cp = '?';
                        if (b < 0x80) {
                            cp = b;
                            ++j;
                        } else if ((b & 0xE0) == 0xC0 && j + 1 < v.strVal.size()) {
                            cp = static_cast<uint16_t>(((b & 0x1F) << 6) | (static_cast<uint8_t>(v.strVal[j + 1]) & 0x3F));
                            j += 2;
                        } else if ((b & 0xF0) == 0xE0 && j + 2 < v.strVal.size()) {
                            cp = static_cast<uint16_t>(((b & 0x0F) << 12) |
                                                       ((static_cast<uint8_t>(v.strVal[j + 1]) & 0x3F) << 6) |
                                                       (static_cast<uint8_t>(v.strVal[j + 2]) & 0x3F));
                            j += 3;
                        } else {
                            ++j;
                        }
                        u16.push_back(cp);
                    }
                    writeSizedHeader(out, 0x60, u16.size());
                    for (size_t j = 0; j < u16.size(); ++j) {
                        writeBeU16(out, u16[j]);
                    }
                }
                break;
            case PlistValue::kData:
                writeSizedHeader(out, 0x40, v.dataVal.size());
                out.insert(out.end(), v.dataVal.begin(), v.dataVal.end());
                break;
            case PlistValue::kArray:
                writeSizedHeader(out, 0xA0, v.arrayVal.size());
                for (size_t j = 0; j < fo.childIndices.size(); ++j) {
                    writeObjRef(out, fo.childIndices[j], refSize);
                }
                break;
            case PlistValue::kDict:
                writeSizedHeader(out, 0xD0, v.dictVal.size());
                for (size_t j = 0; j < fo.childIndices.size(); ++j) {
                    writeObjRef(out, fo.childIndices[j], refSize);
                }
                break;
        }
    }

    const uint64_t offsetTableOffset = out.size();
    const uint8_t offsetSize = offsetTableOffset <= 0xFF ? 1 : (offsetTableOffset <= 0xFFFF ? 2 : 4);
    for (size_t i = 0; i < offsets.size(); ++i) {
        writeObjRef(out, static_cast<uint32_t>(offsets[i]), offsetSize);
    }

    // 32-byte trailer
    for (int i = 0; i < 6; ++i) {
        out.push_back(0);
    }
    out.push_back(offsetSize);
    out.push_back(refSize);
    writeBeU64(out, objs.size());
    writeBeU64(out, rootIdx);
    writeBeU64(out, offsetTableOffset);
    return true;
}

bool decodeBinaryPlist(const uint8_t* data, size_t len, PlistValue& out) {
    if (!data || len < 40 || memcmp(data, "bplist00", 8) != 0) {
        return false;
    }
    const uint8_t* trailer = data + len - 32;
    const uint8_t offsetIntSize = trailer[6];
    const uint8_t refSize = trailer[7];
    if ((offsetIntSize != 1 && offsetIntSize != 2 && offsetIntSize != 4 && offsetIntSize != 8) ||
        (refSize != 1 && refSize != 2 && refSize != 4 && refSize != 8)) {
        return false;
    }
    uint64_t numObjects = 0, topObject = 0, offsetTableOffset = 0;
    if (!readBeUint(trailer + 8, 8, numObjects) || !readBeUint(trailer + 16, 8, topObject) ||
        !readBeUint(trailer + 24, 8, offsetTableOffset)) {
        return false;
    }
    if (numObjects == 0 || numObjects > kMaxObjects || topObject >= numObjects || offsetTableOffset < 8 ||
        offsetTableOffset >= len - 32) {
        return false;
    }
    if (numObjects > (len - 32 - offsetTableOffset) / offsetIntSize) {
        return false;
    }
    return decodeObject(data, len, static_cast<size_t>(offsetTableOffset), numObjects, offsetIntSize, refSize, topObject,
                        out, 0);
}

std::string encodeXmlPlist(const PlistValue& root) {
    std::ostringstream ss;
    ss << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
       << "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
          "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
       << "<plist version=\"1.0\">\n";
    writeXmlValue(root, ss, 0);
    ss << "</plist>\n";
    return ss.str();
}

}  // namespace cp
