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

struct CommitHistoryEntry {
    std::string hash;
    std::string shortHash;
    std::string author;
    std::string date;
    std::string subject;
};

/// Git/JJ File History & Commit-to-Commit Diff (`zd.vcs.diff_history`).
class DiffHistory {
  public:
    static constexpr const char* kExtensionId = "zd.vcs.diff_history";

    void registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse = nullptr);

    /// Loads commit log for `relFile` (or whole repo if empty) via `git log`.
    std::vector<CommitHistoryEntry> loadHistory(const std::filesystem::path& repoRoot,
                                                const std::string& relFile,
                                                zd::resolver::OperationCoordinator& coordinator,
                                                zd::events::EventHub* pulse = nullptr,
                                                int maxCount = 50) const;

    /// Parses tab/pipe delimited `git log --format=%H|%h|%an|%cs|%s` output.
    static std::vector<CommitHistoryEntry> parseGitLogOutput(const std::string& rawOutput);

    /// Fetches file contents at `rev` (`git show <rev>:<relFile>`).
    std::string readFileAtRevision(const std::filesystem::path& repoRoot,
                                   const std::string& rev,
                                   const std::string& relFile,
                                   zd::resolver::OperationCoordinator& coordinator) const;

    /// Returns unified diff between `revA` and `revB` (optionally scoped to `relFile`).
    std::string diffRevisions(const std::filesystem::path& repoRoot,
                              const std::string& revA,
                              const std::string& revB,
                              const std::string& relFile,
                              zd::resolver::OperationCoordinator& coordinator,
                              zd::events::EventHub* pulse = nullptr) const;

    /// Exports a unified patch atomically via WAL under ExclusiveWrite lease.
    bool exportPatch(const std::filesystem::path& outPath,
                     const std::string& patchText,
                     zd::preservation::PreservationService& preservation,
                     zd::resolver::OperationCoordinator& coordinator,
                     zd::events::EventHub* pulse = nullptr,
                     std::string* errorOut = nullptr) const;
};

} // namespace zd::extensions
