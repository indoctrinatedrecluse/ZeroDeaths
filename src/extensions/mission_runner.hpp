// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "ai/model_router.hpp"
#include "build/cmake_project_provider.hpp"
#include "diff/diff_engine.hpp"
#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "preservation/preservation_service.hpp"
#include "quality/quality_tools.hpp"
#include "resolver/operation_coordinator.hpp"
#include "vcs/workspace_manager.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace zd::extensions {

enum class MissionStatus {
    Queued,
    CreatingWorktree,
    Editing,
    Building,
    Testing,
    Repairing,
    ReadyForReview,
    Applied,
    Discarded,
    Failed,
    Cancelled
};

struct MissionEdit {
    std::string relPath;
    std::string content;
};

struct MissionLogEntry {
    std::string stage;   // "worktree", "edit", "build", "test", "repair", "apply", "system"
    std::string summary;
    std::string detail;
    bool ok = true;
};

struct MissionRecord {
    std::string id;
    std::string title;
    std::string prompt;
    std::filesystem::path worktreePath;
    std::string branchOrWorkspaceName;
    std::string providerId;
    std::string modelName;
    int maxRepairRounds = 5;
    int currentRound = 0;
    MissionStatus status = MissionStatus::Queued;
    bool buildPassed = false;
    bool testsPassed = false;
    int testsPassedCount = 0;
    int testsFailedCount = 0;
    std::string lastError;
    std::vector<std::string> touchedFiles;
    std::vector<MissionLogEntry> auditLog;
};

struct MissionRunConfig {
    std::filesystem::path primaryRoot;
    std::filesystem::path buildSubdir = "build/win-x64-debug";
    std::string cmakeExe = "cmake";
    std::string ctestExe = "ctest";
    std::string configurePreset;
    zd::ai::ProviderConfig provider;
    std::string model;
    std::string apiKey;
    std::string endpointOverride;
    std::vector<std::string> contextFiles; // optional workspace-relative seed files
    int maxRepairRounds = 5;
};

/// Autonomous Agent Worktree Mission Runner (`zd.ai.missions`).
/// Spawns isolated jj/Git Agent worktrees, executes closed-loop AI Edit -> Build -> Test -> Repair
/// rounds up to a bounded ceiling, collects real multi-file diffs, and lands patches safely via WAL.
class MissionRunner {
  public:
    static constexpr const char* kExtensionId = "zd.ai.missions";

    static const char* statusLabel(MissionStatus status);
    static bool isTerminal(MissionStatus status);

    /// Registers `zd.ai.missions` with Foundry and emits a Pulse load event.
    void registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse = nullptr);

    /// Resolves `relPath` strictly inside `worktreeRoot`, rejecting absolute paths and `..`.
    static bool resolveSafeWorktreePath(const std::filesystem::path& worktreeRoot,
                                        const std::string& relPath,
                                        std::filesystem::path& outFull);

    /// Parses structured file edits emitted by an AI model:
    /// Supports both JSON `{"edits":[{"path":"...","content":"..."}]}`
    /// and delimited `<<<FILE:rel/path>>>\n...\n<<<END>>>` blocks.
    static std::vector<MissionEdit> parseModelEdits(const std::string& modelOutput);

    /// Builds a structured repair prompt from the mission goal, diagnostics, and failing tests.
    static std::string buildMissionPrompt(
        const MissionRecord& mission,
        const std::vector<std::pair<std::string, std::string>>& seedFileContents,
        const std::vector<zd::build::CompilerDiagnostic>& buildErrors,
        const std::vector<zd::quality::TestCaseResult>& failedTests,
        const std::string& rawBuildTail);

    /// Creates a new queued mission record (does not mutate disk yet).
    std::string enqueueMission(const std::string& title,
                               const std::string& prompt,
                               const std::string& providerId,
                               const std::string& modelName,
                               int maxRepairRounds = 5,
                               zd::events::EventHub* pulse = nullptr);

    /// Requests cooperative cancellation of a running mission.
    void requestCancel(const std::string& missionId);

    /// Runs the full isolated worktree Edit -> Build -> Test -> Self-Heal loop (call from worker thread).
    bool executeMission(const std::string& missionId,
                        const MissionRunConfig& cfg,
                        zd::vcs::WorkspaceManager& vcs,
                        zd::preservation::PreservationService& preservation,
                        zd::resolver::OperationCoordinator& coordinator,
                        zd::events::EventHub* pulse = nullptr,
                        std::function<std::string(const std::string& prompt, std::string& errOut)> llmOverride = {});

    /// Builds real multi-file diffs comparing touched files in the mission worktree against `primaryRoot`.
    std::vector<zd::diff::FileDiffDocument> collectMissionDiffs(const std::string& missionId,
                                                                const std::filesystem::path& primaryRoot) const;

    /// Applies all touched files from the mission worktree to `primaryRoot` atomically via WAL under lease.
    bool applyMissionToPrimary(const std::string& missionId,
                               const std::filesystem::path& primaryRoot,
                               zd::preservation::PreservationService& preservation,
                               zd::resolver::OperationCoordinator& coordinator,
                               zd::events::EventHub* pulse = nullptr,
                               std::string* errorOut = nullptr);

    /// Removes the mission's isolated worktree safely and marks the mission Discarded.
    bool discardMission(const std::string& missionId,
                        zd::vcs::WorkspaceManager& vcs,
                        zd::resolver::OperationCoordinator& coordinator,
                        zd::events::EventHub* pulse = nullptr,
                        std::string* errorOut = nullptr);

    std::vector<MissionRecord> missions() const;
    bool findMission(const std::string& id, MissionRecord& out) const;
    bool removeMissionRecord(const std::string& id);

    bool saveToFile(const std::filesystem::path& path,
                    zd::preservation::PreservationService& preservation,
                    zd::resolver::OperationCoordinator& coordinator,
                    zd::events::EventHub* pulse = nullptr,
                    std::string* errorOut = nullptr) const;
    bool loadFromFile(const std::filesystem::path& path);

  private:
    void setStatus(const std::string& id, MissionStatus st);
    void appendLog(const std::string& id, MissionLogEntry entry);
    std::string buildUniqueId();

    mutable std::mutex mutex_;
    std::uint64_t nextSeq_ = 1;
    std::vector<MissionRecord> missions_;
    std::unordered_map<std::string, std::shared_ptr<std::atomic<bool>>> cancelFlags_;
};

} // namespace zd::extensions
