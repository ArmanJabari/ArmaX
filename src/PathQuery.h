#pragma once

#include <cstdint>
#include <string>

#include "Protocol.h"

namespace PathQuery {

enum : uint8_t {
    ErrNotFound = 1,
    ErrIsDirectory = 2,
    ErrFailed = 3,
    ErrBadName = 4
};

inline bool IsPlainAscii(const std::string& s) {
    for (size_t i = 0; i < s.size(); i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c > 0x7E)
            return false;
    }
    return true;
}

inline std::string AsciiOnly(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        if ((unsigned char)s[i] < 0x80)
            out.push_back(s[i]);
    }
    return out;
}

inline std::string Trim(const std::string& s) {
    size_t a = 0;
    size_t b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n'))
        a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n'))
        b--;
    return s.substr(a, b - a);
}

inline std::string Normalize(const std::string& in) {
    std::string s = Trim(in);
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"')
        s = Trim(s.substr(1, s.size() - 2));
    return s;
}

inline std::string Resolve(const std::string& queried, const std::string& lastDropped) {
    std::string q = Normalize(queried);
    if (!lastDropped.empty() && AsciiOnly(lastDropped) != lastDropped && q == AsciiOnly(lastDropped))
        return lastDropped;
    return q;
}

inline std::string BuildDropPath(const std::string& path) {
    std::string pkt;
    pkt.push_back((char)PKT_OUT_PREFIX);
    pkt.push_back((char)PKT_OUT_DROP);
    pkt += path;
    pkt.push_back('\n');
    return pkt;
}

inline std::string BuildFileInfo(uint64_t size, const std::string& name) {
    std::string pkt;
    pkt.push_back((char)PKT_OUT_PREFIX);
    pkt.push_back((char)PKT_OUT_FILEINFO);
    pkt += std::to_string(size);
    pkt.push_back(' ');
    pkt += name;
    pkt.push_back('\n');
    return pkt;
}

inline std::string BuildPathErr(uint8_t code) {
    std::string pkt;
    pkt.push_back((char)PKT_OUT_PREFIX);
    pkt.push_back((char)PKT_OUT_PATHERR);
    pkt.push_back((char)code);
    return pkt;
}

}
