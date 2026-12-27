// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <cerrno>
#include <charconv>
#include <cstddef>
#include <cstdlib>
#include <limits>
#include <string>
#include <string_view>

namespace zd::util {

inline std::string_view trimNumericView(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.remove_suffix(1);
    }
    return s;
}

inline bool parseLongLongSafe(std::string_view input, long long& out, int base = 10) {
    std::string_view s = trimNumericView(input);
    if (s.empty()) return false;
    bool negative = false;
    if (s.front() == '+') {
        s.remove_prefix(1);
    } else if (s.front() == '-') {
        negative = true;
        s.remove_prefix(1);
    }
    if (base == 16 && s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s.remove_prefix(2);
    }
    if (s.empty()) return false;
    unsigned long long mag = 0;
    const auto res = std::from_chars(s.data(), s.data() + s.size(), mag, base);
    if (res.ec != std::errc() || res.ptr != s.data() + s.size()) return false;
    if (negative) {
        if (mag > static_cast<unsigned long long>(std::numeric_limits<long long>::max()) + 1ull) return false;
        out = (mag == static_cast<unsigned long long>(std::numeric_limits<long long>::max()) + 1ull)
                  ? std::numeric_limits<long long>::min()
                  : -static_cast<long long>(mag);
    } else {
        if (mag > static_cast<unsigned long long>(std::numeric_limits<long long>::max())) return false;
        out = static_cast<long long>(mag);
    }
    return true;
}

inline int parseIntOr(std::string_view input, int fallback = 0, int base = 10) {
    long long v = 0;
    if (!parseLongLongSafe(input, v, base)) return fallback;
    if (v < std::numeric_limits<int>::min() || v > std::numeric_limits<int>::max()) return fallback;
    return static_cast<int>(v);
}

inline std::size_t parseSizeOr(std::string_view input, std::size_t fallback = 0, int base = 10) {
    long long v = 0;
    if (!parseLongLongSafe(input, v, base)) return fallback;
    if (v < 0) return fallback;
    return static_cast<std::size_t>(v);
}

inline double parseDoubleOr(std::string_view input, double fallback = 0.0) {
    std::string_view s = trimNumericView(input);
    if (s.empty()) return fallback;
    const std::string tmp(s);
    errno = 0;
    char* end = nullptr;
    const double v = std::strtod(tmp.c_str(), &end);
    if (end == tmp.c_str()) return fallback;
    return v;
}

} // namespace zd::util
