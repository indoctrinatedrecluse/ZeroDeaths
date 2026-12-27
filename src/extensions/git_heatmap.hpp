// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "resolver/operation_coordinator.hpp"

#include <array>
#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

struct FileChurnEntry {
    std::string path;
    int commits = 0;
    int added = 0;
    int deleted = 0;
};

struct ContributorEntry {
    std::string author;
    int commits = 0;
    int added = 0;
    int deleted = 0;
};

struct GitHeatmapReport {
    bool ok = false;
    std::string error;
    int totalCommits = 0;
    std::vector<FileChurnEntry> hotspots;
    std::vector<ContributorEntry> contributors;
    std::array<int, 84> dailyCommits{}; // last 12 weeks (oldest -> newest)
    int maxDailyCommits = 0;
};

/// Real git-log churn hotspots, contributor breakdown & 12-week heatmap (`zd.ui.git_heatmap`).
class GitHeatmap {
  public:
    static constexpr const char* kExtensionId = "zd.ui.git_heatmap";
    static constexpr const char* kResourceKey = "ui.git_heatmap";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static GitHeatmapReport parseGitLogNumstat(const std::string& raw,
                                               const std::string& todayIso = {});

    GitHeatmapReport analyzeRepo(const std::filesystem::path& repoRoot,
                                 const std::string& gitExe,
                                 zd::resolver::OperationCoordinator& coordinator,
                                 zd::events::EventHub* pulse = nullptr,
                                 int maxCommits = 250) const;
};

} // namespace zd::extensions
