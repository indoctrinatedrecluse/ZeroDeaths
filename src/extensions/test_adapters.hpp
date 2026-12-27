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

struct DiscoveredTestCase {
    std::string framework; // "gtest", "catch2", "doctest"
    std::string suite;
    std::string name;
    std::string file;
    std::string relPath;
    int line = 1;
};

/// Test Framework Adapter (GoogleTest / Catch2 / doctest) (`zd.test.adapters`).
class TestFrameworkAdapter {
  public:
    static constexpr const char* kExtensionId = "zd.test.adapters";
    static constexpr const char* kResourceKey = "test.discovery";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static std::vector<DiscoveredTestCase> scanText(const std::string& text,
                                                    const std::string& file,
                                                    const std::string& relPath);

    std::vector<DiscoveredTestCase> discoverWorkspace(const std::filesystem::path& workspaceRoot,
                                                      const std::vector<std::filesystem::path>& files,
                                                      zd::resolver::OperationCoordinator& coordinator,
                                                      zd::events::EventHub* pulse = nullptr) const;
};

} // namespace zd::extensions
