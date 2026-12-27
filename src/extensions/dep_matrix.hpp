// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "resolver/operation_coordinator.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

struct DepMatrixReport {
    std::vector<std::string> modules;         // short display names (max N)
    std::vector<std::string> modulePaths;     // full/relative paths
    std::vector<std::vector<int>> adjacency;  // adjacency[row][col] > 0 means row includes col
    std::vector<int> fanOut;
    std::vector<int> fanIn;
    std::vector<std::pair<int, int>> cyclicPairs;
    int totalEdges = 0;
};

/// Real N×N `#include` / module dependency matrix analyzer (`zd.ui.dep_matrix`).
class DepMatrixAnalyzer {
  public:
    static constexpr const char* kExtensionId = "zd.ui.dep_matrix";
    static constexpr const char* kResourceKey = "ui.dep_matrix";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static DepMatrixReport buildFromSources(
        const std::vector<std::pair<std::string, std::string>>& filesAndContents,
        std::size_t maxModules = 28);

    DepMatrixReport scanWorkspace(const std::filesystem::path& workspaceRoot,
                                  const std::vector<std::filesystem::path>& files,
                                  zd::resolver::OperationCoordinator& coordinator,
                                  zd::events::EventHub* pulse = nullptr,
                                  std::size_t maxModules = 28) const;
};

} // namespace zd::extensions
