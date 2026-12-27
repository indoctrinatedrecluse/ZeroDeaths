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

struct TodoItem {
    std::string tag; // "TODO", "FIXME", "HACK", "BUG", "NOTE", "XXX"
    std::string file;
    std::string relPath;
    int line = 1;
    std::string text;
};

struct TodoScanSummary {
    int total = 0;
    int todoCount = 0;
    int fixmeCount = 0;
    int bugCount = 0;
    int hackCount = 0;
    int noteCount = 0;
};

/// TODO / FIXME / HACK Explorer extension (`zd.ui.todos`).
class TodoScanner {
  public:
    static constexpr const char* kExtensionId = "zd.ui.todos";
    static constexpr const char* kResourceKey = "workspace.todo_scan";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    /// Scans the supplied files under a SharedRead lease and emits a Pulse summary event.
    std::vector<TodoItem> scanFiles(const std::filesystem::path& workspaceRoot,
                                    const std::vector<std::filesystem::path>& files,
                                    zd::resolver::OperationCoordinator& coordinator,
                                    zd::events::EventHub* pulse = nullptr) const;

    /// Pure text scan helper (used by both async scanner and unit tests).
    static std::vector<TodoItem> scanText(const std::string& text,
                                          const std::string& file,
                                          const std::string& relPath);

    static TodoScanSummary summarize(const std::vector<TodoItem>& items);
};

} // namespace zd::extensions
