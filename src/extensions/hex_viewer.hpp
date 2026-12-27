// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "resolver/operation_coordinator.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

struct HexPage {
    std::string file;
    std::uint64_t fileSize = 0;
    std::uint64_t offset = 0;
    std::vector<std::uint8_t> bytes;
    std::string formatted;
    std::vector<std::string> asciiStrings;
    std::string error;
};

/// Hex & Binary Inspector (`zd.ui.hexview`).
class HexViewer {
  public:
    static constexpr const char* kExtensionId = "zd.ui.hexview";
    static constexpr const char* kResourceKey = "file.hex";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    HexPage readPage(const std::filesystem::path& filePath,
                     std::uint64_t offset,
                     std::size_t maxBytes,
                     zd::resolver::OperationCoordinator& coordinator,
                     zd::events::EventHub* pulse = nullptr) const;

    static std::string formatHexDump(const std::vector<std::uint8_t>& bytes,
                                     std::uint64_t baseOffset = 0,
                                     std::size_t bytesPerRow = 16);
    static std::vector<std::string> extractStrings(const std::vector<std::uint8_t>& bytes,
                                                   std::size_t minLen = 4,
                                                   std::size_t maxCount = 64);
};

} // namespace zd::extensions
