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

struct BookmarkEntry {
    std::string id;
    std::string file;
    int line = 1;
    std::string label;
    std::string group = "default";
};

/// Bookmarks & Breakpoint Presets extension (`zd.editor.bookmarks`).
class BookmarkManager {
  public:
    static constexpr const char* kExtensionId = "zd.editor.bookmarks";
    static constexpr const char* kResourceKey = "bookmarks.store";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    const std::vector<BookmarkEntry>& all() const { return bookmarks_; }
    std::vector<BookmarkEntry> filter(const std::string& query) const;

    bool toggle(const std::string& file,
                int line,
                const std::string& label,
                zd::resolver::OperationCoordinator& coordinator,
                zd::events::EventHub& pulse,
                bool* addedOut = nullptr,
                std::string* errorOut = nullptr);

    bool remove(const std::string& id,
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

    static std::string toJson(const std::vector<BookmarkEntry>& items);
    static bool fromJson(const std::string& jsonText, std::vector<BookmarkEntry>& out);

  private:
    std::vector<BookmarkEntry> bookmarks_;
};

} // namespace zd::extensions
