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

struct DocEntry {
    std::string id;
    std::string title;
    std::string category; // "STL", "Concurrency", "CMake", "VCS", "IDE", "TUI", "Docs"
    std::string summary;
    std::string body;
    std::string example;
    std::string sourceFile; // non-empty for indexed workspace Markdown files
};

/// Searchable Offline Documentation Browser (`zd.docs.browser`).
/// Combines built-in C++20/CMake/VCS/IDE/TUI reference cards with indexed workspace docs.
class DocsBrowser {
  public:
    static constexpr const char* kExtensionId = "zd.docs.browser";
    static constexpr const char* kResourceKey = "docs.browser";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);
    void seedBuiltins();

    void indexWorkspaceDocs(const std::filesystem::path& workspaceRoot,
                            zd::resolver::OperationCoordinator& coordinator,
                            zd::events::EventHub* pulse = nullptr);

    const std::vector<DocEntry>& all() const { return entries_; }
    std::vector<DocEntry> search(const std::string& query, const std::string& category = {}) const;

  private:
    std::vector<DocEntry> entries_;
};

} // namespace zd::extensions
