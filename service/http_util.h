// http_util.h — tiny dependency-free JSON request parsing / response helpers
// shared between the table-compilation HTTP service and the table-guard
// verification manager. The parser is intentionally minimal: it extracts
// numeric/array/bool/string fields from request bodies; the service emits JSON
// by hand.
#pragma once

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <initializer_list>
#include <sstream>
#include <string>
#include <vector>

namespace httputil {

// Find `"key"` followed by ':' and return the position of the value.
inline bool findValue(const std::string& body, const std::string& key,
                      size_t& pos) {
    std::string pat = "\"" + key + "\"";
    size_t k = body.find(pat);
    while (k != std::string::npos) {
        size_t p = k + pat.size();
        while (p < body.size() && std::isspace((unsigned char)body[p])) ++p;
        if (p < body.size() && body[p] == ':') {
            ++p;
            while (p < body.size() && std::isspace((unsigned char)body[p])) ++p;
            pos = p;
            return true;
        }
        k = body.find(pat, k + 1);
    }
    return false;
}

inline long long parseNumberAt(const std::string& body, size_t p, bool& ok) {
    size_t i = p;
    if (i < body.size() && (body[i] == '-' || body[i] == '+')) ++i;
    size_t start = i;
    while (i < body.size() && std::isdigit((unsigned char)body[i])) ++i;
    if (i == start) { ok = false; return 0; }
    ok = true;
    return std::strtoll(body.substr(p, i - p).c_str(), nullptr, 10);
}

inline bool getInt(const std::string& body, const std::string& key,
                   long long& out) {
    size_t p;
    if (!findValue(body, key, p)) return false;
    bool ok;
    long long v = parseNumberAt(body, p, ok);
    if (!ok) return false;
    out = v;
    return true;
}

inline bool getIntAny(const std::string& body,
                      std::initializer_list<const char*> keys,
                      long long& out) {
    for (const char* k : keys) {
        if (getInt(body, k, out)) return true;
    }
    return false;
}

inline bool getBoolAny(const std::string& body,
                       std::initializer_list<const char*> keys, bool& out) {
    for (const char* k : keys) {
        size_t p;
        if (!findValue(body, k, p)) continue;
        if (body.compare(p, 4, "true") == 0) { out = true; return true; }
        if (body.compare(p, 5, "false") == 0) { out = false; return true; }
    }
    return false;
}

// Extract an integer array for key; an empty vector means absent/unparseable.
inline bool getIntArray(const std::string& body, const std::string& key,
                        std::vector<int>& out) {
    size_t p;
    if (!findValue(body, key, p)) return false;
    if (p >= body.size() || body[p] != '[') return false;
    size_t i = p + 1;
    while (i < body.size() && body[i] != ']') {
        while (i < body.size() &&
               (std::isspace((unsigned char)body[i]) || body[i] == ',')) ++i;
        if (i < body.size() && body[i] == ']') break;
        bool ok;
        long long v = parseNumberAt(body, i, ok);
        if (!ok) return false;
        out.push_back((int)v);
        while (i < body.size() && body[i] != ',' && body[i] != ']') ++i;
        if (i < body.size() && body[i] == ',') ++i;
    }
    return true;
}

// Read the first present integer-array field among several aliases.
inline bool getIntArrayAny(const std::string& body,
                           std::initializer_list<const char*> keys,
                           std::vector<int>& out) {
    for (const char* k : keys) {
        std::vector<int> tmp;
        if (getIntArray(body, k, tmp) && !tmp.empty()) {
            out = std::move(tmp);
            return true;
        }
    }
    // A present but empty/zero array is still a present field.
    for (const char* k : keys) {
        size_t p;
        if (findValue(body, k, p) && p < body.size() && body[p] == '[') {
            std::vector<int> tmp;
            if (getIntArray(body, k, tmp)) { out = std::move(tmp); return true; }
        }
    }
    return false;
}

inline std::string jsonEscape(const std::string& s) {
    std::string o;
    for (char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default: o += c;
        }
    }
    return o;
}

inline std::string intArrayJson(const std::vector<int>& v) {
    std::string o = "[";
    for (size_t i = 0; i < v.size(); ++i) {
        if (i) o += ",";
        o += std::to_string(v[i]);
    }
    o += "]";
    return o;
}

inline std::string doubleArrayJson(const std::vector<double>& v) {
    std::ostringstream os;
    os << "[";
    for (size_t i = 0; i < v.size(); ++i) {
        if (i) os << ",";
        os << std::fixed;
        os.precision(6);
        os << v[i];
    }
    os << "]";
    return os.str();
}

}  // namespace httputil
