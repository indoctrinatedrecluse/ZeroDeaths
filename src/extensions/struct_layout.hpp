// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace zd::extensions {

struct StructFieldLayout {
    std::string type;
    std::string name;
    std::size_t sizeBytes = 0;
    std::size_t alignBytes = 1;
    std::size_t offsetBytes = 0;
    std::size_t paddingBefore = 0;
    std::size_t arrayCount = 1;
};

struct StructLayoutReport {
    std::string structName;
    std::size_t packValue = 0; // 0 = natural alignment
    std::vector<StructFieldLayout> fields;
    std::size_t totalSize = 0;
    std::size_t maxAlign = 1;
    std::size_t tailPadding = 0;
    std::size_t totalPadding = 0;
    std::size_t cacheLines = 0;
    std::vector<StructFieldLayout> optimalOrder;
    std::size_t optimalSize = 0;
    std::string reorderedSnippet;
};

/// C/C++ Struct Padding & Memory Layout Visualizer (`zd.ui.struct_layout`).
class StructLayoutAnalyzer {
  public:
    static constexpr const char* kExtensionId = "zd.ui.struct_layout";

    void registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse = nullptr);

    /// Parses all `struct`/`class` definitions in C/C++ code and computes exact byte layout.
    static std::vector<StructLayoutReport> analyzeCode(const std::string& cppSource,
                                                       std::size_t packValue = 0,
                                                       std::size_t pointerSize = 8);

    /// Returns {sizeBytes, alignBytes} for a common C/C++ primitive/pointer type.
    static std::pair<std::size_t, std::size_t> typeMetrics(const std::string& typeStr,
                                                           std::size_t pointerSize = 8);
};

} // namespace zd::extensions
