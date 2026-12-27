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

struct SnippetEntry {
    std::string id;
    std::string title;
    std::string prefix;
    std::string language; // "cpp", "c", "cmake", "rust", "general"
    std::string description;
    std::string body;
    bool builtin = false;
};

/// Snippet Management Extension (`zd.editor.snippets`).
/// Registered with Foundry (`ExtensionManager`), coordinated with Resolve
/// (`OperationCoordinator` leases), and reports lifecycle events to Pulse (`EventHub`).
class SnippetManager {
  public:
    static constexpr const char* kExtensionId = "zd.editor.snippets";
    static constexpr const char* kResourceKey = "snippets.store";

    /// Registers the extension manifest with Foundry and seeds built-in snippets.
    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    void seedBuiltins();
    std::vector<SnippetEntry> filter(const std::string& query, const std::string& language = {}) const;
    const std::vector<SnippetEntry>& all() const { return snippets_; }

    /// Creates or updates a user snippet under a Resolve exclusive-write lease,
    /// saves atomically via PreservationService, and publishes a Pulse event.
    bool upsertUserSnippet(SnippetEntry entry,
                           zd::resolver::OperationCoordinator& coordinator,
                           zd::events::EventHub& pulse,
                           std::string* errorOut = nullptr);

    bool removeSnippet(const std::string& id,
                       zd::resolver::OperationCoordinator& coordinator,
                       zd::events::EventHub& pulse,
                       std::string* errorOut = nullptr);

    bool loadFromFile(const std::filesystem::path& filePath,
                      zd::events::EventHub* pulse = nullptr);

    bool saveToFile(const std::filesystem::path& filePath,
                    zd::preservation::PreservationService& preservation,
                    zd::resolver::OperationCoordinator& coordinator,
                    zd::events::EventHub& pulse,
                    std::string* errorOut = nullptr) const;

    static std::string toJson(const std::vector<SnippetEntry>& items);
    static bool fromJson(const std::string& jsonText, std::vector<SnippetEntry>& out);

  private:
    std::vector<SnippetEntry> snippets_;
};

} // namespace zd::extensions
