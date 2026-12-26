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

    // Open-context restore (active file, open tabs, caret, live preview)
    std::string lastActiveFile;
    int lastCaretRow = 0;
    int lastCaretCol = 0;
    std::vector<std::string> openFiles;
    bool livePreviewOpen = false;
    std::string livePreviewFile;

    static std::string toJson(const IdeWorkspaceState& state);
    static bool fromJson(const std::string& jsonText, IdeWorkspaceState& out);

    static bool saveToFile(const std::filesystem::path& filePath, const IdeWorkspaceState& state);
    static bool loadFromFile(const std::filesystem::path& filePath, IdeWorkspaceState& out);
};

/// Global cross-session state saved under `%LOCALAPPDATA%\ZeroDeaths\session.json`
/// so relaunching the IDE automatically restores the last opened workspace.
struct GlobalSessionState {
    std::string lastWorkspace;
    std::vector<std::string> recentWorkspaces;
    float uiScale = 1.42f;

    static std::filesystem::path defaultPath();
    static bool save(const GlobalSessionState& state);
    static bool load(GlobalSessionState& out);
    static void recordWorkspace(const std::filesystem::path& ws);
};

} // namespace zd::core
