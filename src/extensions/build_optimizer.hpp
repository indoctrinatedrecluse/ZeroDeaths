// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

struct HeaderFanIn {
    std::string header;
    int includeCount = 0;
    bool isStdHeader = false;
    bool isHeavyHeader = false;
    bool recommendPch = false;
};

struct HeavyPublicIncludeWarning {
    std::string publicHeader;
    std::string heavyInclude;
    int line = 0;
};

struct UnityGroupSuggestion {
    std::string directory;
    std::vector<std::string> sourceFiles;
};

struct BuildOptReport {
    int filesScanned = 0;
    std::vector<HeaderFanIn> topHeaders;
    std::vector<HeavyPublicIncludeWarning> publicWarnings;
    std::vector<UnityGroupSuggestion> unityGroups;
    std::string generatedPchCmake;
};

/// C++ Header Optimizer & PCH / Unity Build Studio (`zd.cpp.build_opt`).
class BuildOptimizer {
  public:
    static constexpr const char* kExtensionId = "zd.cpp.build_opt";

    void registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse = nullptr);

    /// Scans workspace C/C++ files under SharedRead lease and builds PCH/Unity advice.
    BuildOptReport analyzeWorkspace(const std::filesystem::path& workspaceRoot,
                                    const std::vector<std::filesystem::path>& files,
                                    zd::resolver::OperationCoordinator& coordinator,
                                    zd::events::EventHub* pulse = nullptr,
                                    int pchThreshold = 3) const;

    /// Saves generated `cmake/zd_pch.cmake` atomically via WAL under ExclusiveWrite lease.
    bool writePchCmake(const std::filesystem::path& outPath,
                       const std::string& cmakeContent,
                       zd::preservation::PreservationService& preservation,
                       zd::resolver::OperationCoordinator& coordinator,
                       zd::events::EventHub* pulse = nullptr,
                       std::string* errorOut = nullptr) const;
};

} // namespace zd::extensions
