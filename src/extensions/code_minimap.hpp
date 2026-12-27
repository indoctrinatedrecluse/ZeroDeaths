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

enum class MinimapLineKind : std::uint8_t {
    Empty,
    Code,
    Comment,
    Preprocessor,
    FunctionOrType,
    TodoMarker
};

struct MinimapLine {
    int lineNumber = 0;
    int indent = 0;
    int length = 0;
    MinimapLineKind kind = MinimapLineKind::Empty;
};

struct MinimapSnapshot {
    std::string filePath;
    int totalLines = 0;
    int codeLines = 0;
    int commentLines = 0;
    int todoLines = 0;
    std::vector<MinimapLine> lines;
};

/// Real dynamic code density & diagnostics minimap analyzer (`zd.ui.minimap`).
class CodeMinimap {
  public:
    static constexpr const char* kExtensionId = "zd.ui.minimap";
    static constexpr const char* kResourceKey = "ui.minimap";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static MinimapSnapshot analyzeText(const std::string& text, const std::string& label = {});
    static MinimapSnapshot analyzeFile(const std::filesystem::path& filePath);
    MinimapSnapshot analyzeFileWithLease(const std::filesystem::path& filePath,
                                         zd::resolver::OperationCoordinator& coordinator,
                                         zd::events::EventHub* pulse = nullptr) const;
};

} // namespace zd::extensions
