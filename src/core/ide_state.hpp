// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "debug/dap_client.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace zd::core {

/// Persistent per-workspace IDE state saved under `<workspace>/.zerodeaths/state.json`.
struct IdeWorkspaceState {
    bool sidebarOpen = true;
    bool bottomOpen = false;
    float sidebarWidth = 285.0f;
    float bottomHeight = 215.0f;
    int activeSidebar = 0;
    int activeBottom = 0;
    std::string activePreset;
    std::string selectedTargetId;
    bool preferLocalAi = false;
    bool debugStopOnEntry = false;
    bool formatOnSave = false;
    bool showToasts = true;
    std::string aiModelOverride;
    std::vector<zd::debug::Breakpoint> breakpoints;
    std::vector<std::string> watchExpressions;
    std::string modelRouterJson;

    static std::string toJson(const IdeWorkspaceState& state);
    static bool fromJson(const std::string& jsonText, IdeWorkspaceState& out);

    static bool saveToFile(const std::filesystem::path& filePath, const IdeWorkspaceState& state);
    static bool loadFromFile(const std::filesystem::path& filePath, IdeWorkspaceState& out);
};

} // namespace zd::core
