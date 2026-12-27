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

struct FileTimelineEntry {
    std::string commitId;
    std::string author;
    std::string date;
    std::string summary;
};

/// Git Blame & File Timeline (`zd.ui.timeline`).
class FileTimeline {
  public:
    static constexpr const char* kExtensionId = "zd.ui.timeline";
    static constexpr const char* kResourceKey = "vcs.timeline";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static std::vector<FileTimelineEntry> parseGitLogOutput(const std::string& raw);

    std::vector<FileTimelineEntry> loadHistory(const std::filesystem::path& repoRoot,
                                               const std::filesystem::path& filePath,
                                               const std::string& gitExe,
                                               zd::resolver::OperationCoordinator& coordinator,
                                               zd::events::EventHub* pulse = nullptr) const;
};

} // namespace zd::extensions
