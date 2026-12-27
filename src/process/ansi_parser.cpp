// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "process/ansi_parser.hpp"

#include <cstdlib>
#include <sstream>

namespace zd::process {

namespace {

// Pack R,G,B,A into 0xAABBGGRR (matches ImU32 / IM_COL32 layout on little-endian)
constexpr std::uint32_t packAbgr(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a = 255) {
    return (static_cast<std::uint32_t>(a) << 24) |
           (static_cast<std::uint32_t>(b) << 16) |
           (static_cast<std::uint32_t>(g) << 8) |
           static_cast<std::uint32_t>(r);
}

// Skull & Bones tuned ANSI 16-color palette
std::uint32_t ansiBasicColor(int code, bool bright) {
    switch (code) {
    case 0: return bright ? packAbgr(110, 118, 129) : packAbgr(38, 42, 52);    // black / ash
    case 1: return bright ? packAbgr(240, 96, 108) : packAbgr(208, 66, 78);    // crimson
    case 2: return bright ? packAbgr(126, 231, 135) : packAbgr(95, 200, 115);  // green
    case 3: return bright ? packAbgr(248, 214, 110) : packAbgr(229, 185, 75);  // gold
    case 4: return bright ? packAbgr(121, 192, 255) : packAbgr(88, 152, 224);  // ice blue
    case 5: return bright ? packAbgr(210, 168, 255) : packAbgr(178, 130, 224); // violet
    case 6: return bright ? packAbgr(120, 220, 228) : packAbgr(84, 184, 196);  // cyan
    case 7: return bright ? packAbgr(250, 246, 238) : packAbgr(234, 228, 215); // bone ivory
    default: return packAbgr(234, 228, 215);
    }
}

void applySgrCodes(const std::string& params,
                   bool& hasColor,
                   std::uint32_t& color,
                   bool& bold) {
    if (params.empty()) {
        hasColor = false;
        bold = false;
        return;
    }

    std::vector<int> codes;
    std::istringstream iss(params);
    std::string tok;
    while (std::getline(iss, tok, ';')) {
        if (tok.empty()) {
            codes.push_back(0);
        } else {
            codes.push_back(std::atoi(tok.c_str()));
        }
    }

    for (std::size_t i = 0; i < codes.size(); ++i) {
        const int c = codes[i];
        if (c == 0) {
            hasColor = false;
            bold = false;
        } else if (c == 1) {
            bold = true;
        } else if (c == 22) {
            bold = false;
        } else if (c == 39) {
            hasColor = false;
        } else if (c >= 30 && c <= 37) {
            hasColor = true;
            color = ansiBasicColor(c - 30, bold);
        } else if (c >= 90 && c <= 97) {
            hasColor = true;
            color = ansiBasicColor(c - 90, true);
        } else if (c == 38 && i + 4 < codes.size() && codes[i + 1] == 2) {
            hasColor = true;
            color = packAbgr(static_cast<std::uint8_t>(codes[i + 2]),
                             static_cast<std::uint8_t>(codes[i + 3]),
                             static_cast<std::uint8_t>(codes[i + 4]));
            i += 4;
        } else if (c == 38 && i + 2 < codes.size() && codes[i + 1] == 5) {
            const int idx = codes[i + 2];
            if (idx >= 0 && idx < 8) {
                hasColor = true;
                color = ansiBasicColor(idx, false);
            } else if (idx >= 8 && idx < 16) {
                hasColor = true;
                color = ansiBasicColor(idx - 8, true);
            }
            i += 2;
        }
    }
}

} // namespace

std::vector<AnsiSegment> AnsiParser::parseLine(const std::string& raw) {
    std::vector<AnsiSegment> out;
    std::string current;
    bool hasColor = false;
    bool bold = false;
    std::uint32_t color = packAbgr(234, 228, 215);

    auto flush = [&]() {
        if (!current.empty()) {
            out.push_back({std::move(current), color, hasColor, bold});
            current.clear();
        }
    };

    std::size_t i = 0;
    while (i < raw.size()) {
        if (raw[i] == '\x1b' && i + 1 < raw.size()) {
            const char next = raw[i + 1];
            if (next == '[') {
                // CSI sequence: find final byte in 0x40..0x7E
                std::size_t j = i + 2;
                while (j < raw.size() && (static_cast<unsigned char>(raw[j]) < 0x40 ||
                                          static_cast<unsigned char>(raw[j]) > 0x7E)) {
                    ++j;
                }
                if (j < raw.size()) {
                    if (raw[j] == 'm') {
                        flush();
                        applySgrCodes(raw.substr(i + 2, j - (i + 2)), hasColor, color, bold);
                    }
                    i = j + 1;
                    continue;
                }
            } else if (next == ']') {
                // OSC sequence terminated by BEL (\x07) or ST (\x1b\\)
                std::size_t j = i + 2;
                while (j < raw.size()) {
                    if (raw[j] == '\x07') {
                        ++j;
                        break;
                    }
                    if (raw[j] == '\x1b' && j + 1 < raw.size() && raw[j + 1] == '\\') {
                        j += 2;
                        break;
                    }
                    ++j;
                }
                i = j;
                continue;
            } else {
                // Two-byte escape sequence
                i += 2;
                continue;
            }
        }
        current.push_back(raw[i]);
        ++i;
    }
    flush();
    return out;
}

std::string AnsiParser::stripEscapes(const std::string& raw) {
    auto segs = parseLine(raw);
    std::string out;
    for (const auto& s : segs) {
        out += s.text;
    }
    return out;
}

} // namespace zd::process
