// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "resolver/operation_coordinator.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

struct WorkflowStep {
    int number = 0;
    std::string name;
    std::string status;     // "queued", "in_progress", "completed"
    std::string conclusion; // "success", "failure", "cancelled", "skipped", ""
    std::string startedAt;
    std::string completedAt;
};

struct WorkflowJob {
    std::int64_t databaseId = 0;
    std::string name;
    std::string status;
    std::string conclusion;
    std::string startedAt;
    std::string completedAt;
    std::string url;
    std::vector<WorkflowStep> steps;
};

struct WorkflowRun {
    std::int64_t databaseId = 0;
    std::string workflowName;
    std::string displayTitle;
    std::string status;
    std::string conclusion;
    std::string headBranch;
    std::string headSha;
    std::string event;
    std::string createdAt;
    std::string updatedAt;
    std::string url;
    std::vector<WorkflowJob> jobs;
    bool jobsLoaded = false;

    bool isActive() const {
        return status == "queued" || status == "in_progress" ||
               status == "waiting" || status == "requested" || status == "pending";
    }
    bool isFailed() const {
        return conclusion == "failure" || conclusion == "timed_out" ||
               conclusion == "action_required" || conclusion == "startup_failure";
    }
};

struct ActionsFetchResult {
    bool ok = false;
    std::string error;
    std::vector<WorkflowRun> runs;
};

struct ActionsJobsResult {
    bool ok = false;
    std::int64_t runId = 0;
    std::string error;
    std::string status;
    std::string conclusion;
    std::string url;
    std::vector<WorkflowJob> jobs;
};

struct ActionsOpResult {
    bool ok = false;
    std::int64_t runId = 0;
    std::string action; // "cancel", "rerun_failed", "rerun_all"
    std::string message;
};

/// GitHub Actions Workflow Runs Visualizer (`zd.vcs.actions`).
/// Powered by the GitHub CLI (`gh`) with async background fetches, bounded leases,
/// Pulse event reporting, and pure-function JSON parsers for unit testing.
class ActionsStudio {
  public:
    static constexpr const char* kExtensionId = "zd.vcs.actions";
    static constexpr const char* kResourceKey = "vcs.actions";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    /// Silently installs GitHub CLI (`gh`) using the detected system package manager (e.g. `winget`).
    ActionsOpResult installGhSilent(const zd::toolchains::ToolchainInventory& inventory,
                                    zd::resolver::OperationCoordinator& coordinator,
                                    zd::events::EventHub* pulse = nullptr) const;

    /// Parse ISO-8601 UTC timestamps (`2026-12-26T04:14:21Z`) into a compact duration string like `12m 59s`.
    static std::string formatDuration(const std::string& startedAt, const std::string& completedAt);

    /// Pure JSON parser for `gh run list --json ...`.
    static bool parseRunsJson(const std::string& jsonText,
                              std::vector<WorkflowRun>& out,
                              std::string* errorOut = nullptr);

    /// Pure JSON parser for `gh run view <id> --json jobs,status,conclusion,url`.
    static bool parseRunJobsJson(const std::string& jsonText,
                                 std::vector<WorkflowJob>& outJobs,
                                 std::string* outStatus = nullptr,
                                 std::string* outConclusion = nullptr,
                                 std::string* outUrl = nullptr,
                                 std::string* errorOut = nullptr);

    ActionsFetchResult fetchRuns(const std::filesystem::path& repoRoot,
                                 const std::string& ghExe,
                                 zd::resolver::OperationCoordinator& coordinator,
                                 zd::events::EventHub* pulse = nullptr,
                                 int limit = 25) const;

    ActionsJobsResult fetchRunJobs(const std::filesystem::path& repoRoot,
                                   const std::string& ghExe,
                                   std::int64_t runId,
                                   zd::resolver::OperationCoordinator& coordinator,
                                   zd::events::EventHub* pulse = nullptr) const;

    ActionsOpResult cancelRun(const std::filesystem::path& repoRoot,
                              const std::string& ghExe,
                              std::int64_t runId,
                              zd::resolver::OperationCoordinator& coordinator,
                              zd::events::EventHub* pulse = nullptr) const;

    ActionsOpResult rerunRun(const std::filesystem::path& repoRoot,
                             const std::string& ghExe,
                             std::int64_t runId,
                             bool failedOnly,
                             zd::resolver::OperationCoordinator& coordinator,
                             zd::events::EventHub* pulse = nullptr) const;
};

} // namespace zd::extensions
