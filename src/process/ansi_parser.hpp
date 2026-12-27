// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace zd::process {

struct AnsiSegment {
    std::string text;
    std::uint32_t rgba = 0xD7E4EAFFu; // Bone ivory default (ABGR packed for ImU32 or RGBA helper)
    bool hasColor = false;
    bool bold = false;
};

/// Clean C++20 ANSI SGR parser for ConPTY / Ninja / Clang / Jujutsu terminal output.
/// Strips non-SGR CSI and OSC control sequences so raw escape codes never clutter the UI.
class AnsiParser {
  public:
    static std::vector<AnsiSegment> parseLine(const std::string& raw);
    static std::string stripEscapes(const std::string& raw);
};

} // namespace zd::process
