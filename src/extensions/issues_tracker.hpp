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

struct GitHubIssue {
    int number = 0;
    std::string title;
    std::string author;
    std::string state; // "OPEN", "CLOSED"
    std::string url;
    std::string body;
    std::string createdAt;
    std::vector<std::string> labels;
    int commentCount = 0;
};

struct IssuesListResult {
    bool ok = false;
    std::string error;
    std::vector<GitHubIssue> items;
};

struct IssueOpResult {
    bool ok = false;
    int number = 0;
    std::string action;
    std::string message;
};

/// GitHub Issues & Triage Tracker (`zd.vcs.issues`), backed by `gh` CLI.
class IssuesTracker {
  public:
    static constexpr const char* kExtensionId = "zd.vcs.issues";
    static constexpr const char* kResourceKey = "vcs.issues";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static bool parseIssuesJson(const std::string& jsonText,
                                std::vector<GitHubIssue>& out,
                                std::string* errorOut = nullptr);

    static std::string suggestBranchName(int number, const std::string& title);

    IssuesListResult listIssues(const std::filesystem::path& repoRoot,
                                const std::string& ghExe,
                                const std::string& stateFilter,
                                const std::string& labelFilter,
                                zd::resolver::OperationCoordinator& coordinator,
                                zd::events::EventHub* pulse = nullptr,
                                int limit = 30) const;

    IssueOpResult createIssue(const std::filesystem::path& repoRoot,
                              const std::string& ghExe,
                              const std::string& title,
                              const std::string& body,
                              const std::string& label,
                              zd::resolver::OperationCoordinator& coordinator,
                              zd::events::EventHub* pulse = nullptr) const;

    IssueOpResult setIssueState(const std::filesystem::path& repoRoot,
                                const std::string& ghExe,
                                int number,
                                bool reopen,
                                zd::resolver::OperationCoordinator& coordinator,
                                zd::events::EventHub* pulse = nullptr) const;

    IssueOpResult commentIssue(const std::filesystem::path& repoRoot,
                               const std::string& ghExe,
                               int number,
                               const std::string& body,
                               zd::resolver::OperationCoordinator& coordinator,
                               zd::events::EventHub* pulse = nullptr) const;
};

} // namespace zd::extensions
