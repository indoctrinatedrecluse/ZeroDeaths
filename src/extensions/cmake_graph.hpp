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

struct CMakeTargetNode {
    std::string name;
    std::string kind; // "executable", "library"
    std::vector<std::string> linkedLibs;
};

struct CMakeGraphReport {
    std::vector<CMakeTargetNode> targets;
    std::vector<std::string> subdirectories;
};

/// CMake Target & Link Inspector (`zd.build.graph`).
class CMakeGraphInspector {
  public:
    static constexpr const char* kExtensionId = "zd.build.graph";
    static constexpr const char* kResourceKey = "build.target_graph";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static CMakeGraphReport parseCMakeLists(const std::string& text);
    CMakeGraphReport inspectFile(const std::filesystem::path& cmakeListsPath,
                                 zd::resolver::OperationCoordinator& coordinator,
                                 zd::events::EventHub* pulse = nullptr) const;
};

} // namespace zd::extensions
