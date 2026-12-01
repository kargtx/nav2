// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Minimal, bounds-checked Apple Binary Property List (bplist00) & XML Plist codec for CarPlay RTSP/HTTP.
#ifndef CP_ENTRYNAV_CORE_PLIST_HPP
#define CP_ENTRYNAV_CORE_PLIST_HPP

#include <stdint.h>

#include <map>
#include <string>
#include <vector>

namespace cp {

struct PlistValue {
    enum Type { kNull = 0, kBool, kInt, kReal, kString, kData, kArray, kDict };

    Type type;
    bool boolVal;
    int64_t intVal;
    double realVal;
    std::string strVal;
    std::vector<uint8_t> dataVal;
    std::vector<PlistValue> arrayVal;
    std::map<std::string, PlistValue> dictVal;

    PlistValue() : type(kNull), boolVal(false), intVal(0), realVal(0.0) {}

    static PlistValue makeBool(bool v) {
        PlistValue p;
        p.type = kBool;
        p.boolVal = v;
        return p;
    }
    static PlistValue makeInt(int64_t v) {
        PlistValue p;
        p.type = kInt;
        p.intVal = v;
        return p;
    }
    static PlistValue makeReal(double v) {
        PlistValue p;
        p.type = kReal;
        p.realVal = v;
        return p;
    }
    static PlistValue makeString(const std::string& v) {
        PlistValue p;
        p.type = kString;
        p.strVal = v;
        return p;
    }
    static PlistValue makeData(const std::vector<uint8_t>& v) {
        PlistValue p;
        p.type = kData;
        p.dataVal = v;
        return p;
    }
    static PlistValue makeData(const uint8_t* ptr, size_t len) {
        PlistValue p;
        p.type = kData;
        if (ptr && len) {
            p.dataVal.assign(ptr, ptr + len);
        }
        return p;
    }
    static PlistValue makeArray() {
        PlistValue p;
        p.type = kArray;
        return p;
    }
    static PlistValue makeDict() {
        PlistValue p;
        p.type = kDict;
        return p;
    }

    const PlistValue* get(const std::string& key) const {
        if (type != kDict) {
            return nullptr;
        }
        std::map<std::string, PlistValue>::const_iterator it = dictVal.find(key);
        return it == dictVal.end() ? nullptr : &it->second;
    }

    std::string getString(const std::string& key, const std::string& def = "") const {
        const PlistValue* v = get(key);
        return (v && v->type == kString) ? v->strVal : def;
    }

    int64_t getInt(const std::string& key, int64_t def = 0) const {
        const PlistValue* v = get(key);
        return (v && v->type == kInt) ? v->intVal : def;
    }

    bool getBool(const std::string& key, bool def = false) const {
        const PlistValue* v = get(key);
        return (v && v->type == kBool) ? v->boolVal : def;
    }
};

// Encodes PlistValue as Apple Binary Plist v0 ("bplist00").
bool encodeBinaryPlist(const PlistValue& root, std::vector<uint8_t>& out);

// Decodes Apple Binary Plist v0 ("bplist00") with recursion and offset bounds protection.
bool decodeBinaryPlist(const uint8_t* data, size_t len, PlistValue& out);

// Encodes PlistValue as Apple XML Plist 1.0.
std::string encodeXmlPlist(const PlistValue& root);

}  // namespace cp

#endif  // CP_ENTRYNAV_CORE_PLIST_HPP
