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

struct PullRequestItem {
    int number = 0;
    std::string title;
    std::string author;
    std::string state; // "OPEN", "CLOSED", "MERGED"
    std::string headRefName;
    std::string baseRefName;
    std::string url;
    std::string body;
    std::string reviewDecision;
    bool isDraft = false;
    int additions = 0;
    int deletions = 0;
    int changedFiles = 0;
    int checksPassed = 0;
    int checksFailed = 0;
    int checksPending = 0;
};

struct PrListResult {
    bool ok = false;
    std::string error;
    std::vector<PullRequestItem> items;
};

struct PrOpResult {
    bool ok = false;
    int number = 0;
    std::string action;
    std::string message;
};

/// Pull Requests & Code Review Studio (`zd.vcs.prs`), backed by `gh` CLI.
class PrStudio {
  public:
    static constexpr const char* kExtensionId = "zd.vcs.prs";
    static constexpr const char* kResourceKey = "vcs.prs";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static bool parsePrListJson(const std::string& jsonText,
                                std::vector<PullRequestItem>& out,
                                std::string* errorOut = nullptr);

    PrListResult listPrs(const std::filesystem::path& repoRoot,
                         const std::string& ghExe,
                         const std::string& stateFilter,
                         zd::resolver::OperationCoordinator& coordinator,
                         zd::events::EventHub* pulse = nullptr,
                         int limit = 25) const;

    PrOpResult checkoutPr(const std::filesystem::path& repoRoot,
                          const std::string& ghExe,
                          int number,
                          zd::resolver::OperationCoordinator& coordinator,
                          zd::events::EventHub* pulse = nullptr) const;

    PrOpResult commentPr(const std::filesystem::path& repoRoot,
                         const std::string& ghExe,
                         int number,
                         const std::string& body,
                         zd::resolver::OperationCoordinator& coordinator,
                         zd::events::EventHub* pulse = nullptr) const;

    PrOpResult mergePr(const std::filesystem::path& repoRoot,
                       const std::string& ghExe,
                       int number,
                       const std::string& method, // "merge", "squash", "rebase"
                       zd::resolver::OperationCoordinator& coordinator,
                       zd::events::EventHub* pulse = nullptr) const;

    PrOpResult fetchPrDiff(const std::filesystem::path& repoRoot,
                           const std::string& ghExe,
                           int number,
                           zd::resolver::OperationCoordinator& coordinator) const;
};

} // namespace zd::extensions
