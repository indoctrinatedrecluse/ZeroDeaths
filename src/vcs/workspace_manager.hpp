// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace zd::vcs {

enum class RepoKind {
    None,
    GitOnly,
    JjOnly,
    ColocatedJjGit
};

enum class WorkspaceRole {
    Primary,
    Feature,
    Bugfix,
    Agent
};

struct WorkspaceInfo {
    std::string name;
    std::filesystem::path path;
    std::string headRef;       // branch/commit/change id
    WorkspaceRole role = WorkspaceRole::Feature;
    bool isPrimary = false;
};

struct StatusEntry {
    std::string code; // e.g. "M", "A", "D", "??", "C"
    std::string path;
    bool conflicted = false;
    bool staged = false;
};

struct LogEntry {
    std::string id;        // jj change_id or git short SHA
    std::string summary;
    std::string author;
    std::string timestamp;
    bool isWorkingCopy = false;
    std::vector<std::string> parents;
    std::string refs;      // branch/bookmark/tag labels
};

struct BranchInfo {
    std::string name;
    bool isCurrent = false;
    bool isRemote = false;
};

struct OpLogEntry {
    std::string opId;
    std::string description;
    std::string timestamp;
};

struct VcsCommandResult {
    bool ok = false;
    int exitCode = -1;
    std::string stdoutText;
    std::string stderrText;
};

/// Unified VCS & parallel workspace manager built around colocated Jujutsu (`jj`) + Git.
/// Uses `jj` when available (operation-log undo, rebase-safe conflicts, isolated workspaces)
/// and falls back cleanly to `git` worktrees/status/log so Git-only environments work seamlessly.
class WorkspaceManager {
  public:
    WorkspaceManager(std::string jjExecutable = "jj", std::string gitExecutable = "git");

    void setTools(std::string jjExe, std::string gitExe, bool jjAvailable, bool gitAvailable);
    void setRepositoryRoot(const std::filesystem::path& root);

    const std::filesystem::path& root() const { return root_; }
    RepoKind repoKind() const { return repoKind_; }
    bool isJjAvailable() const { return jjAvailable_; }
    bool isGitAvailable() const { return gitAvailable_; }

    static RepoKind detectRepoKind(const std::filesystem::path& dir);

    /// Initializes colocated Jujutsu + Git (`jj git init --colocate`) inside `root_`.
    VcsCommandResult initColocatedJj();

    /// Lists active workspaces (`jj workspace list` or `git worktree list --porcelain`).
    std::vector<WorkspaceInfo> listWorkspaces() const;

    /// Creates a new isolated workspace (e.g. for a feature branch, bugfix, or AI agent).
    VcsCommandResult createWorkspace(const std::string& name,
                                     const std::filesystem::path& targetPath,
                                     WorkspaceRole role = WorkspaceRole::Feature);

    /// Forgets/removes an isolated workspace safely.
    VcsCommandResult removeWorkspace(const WorkspaceInfo& ws);

    /// Reads working-copy status entries (changed / untracked / conflicted).
    std::vector<StatusEntry> readStatus() const;

    /// Reads commit / change history.
    std::vector<LogEntry> readLog(std::size_t maxEntries = 30) const;

    /// Reads Jujutsu operation log for the undo timeline (empty if `jj` is unavailable).
    std::vector<OpLogEntry> readOpLog(std::size_t maxEntries = 20) const;

    /// Undoes the latest Jujutsu operation (`jj undo`).
    VcsCommandResult undoLastOperation();

    /// Reads file contents at HEAD (`git show HEAD:<path>` or `jj file show`).
    VcsCommandResult readHeadFile(const std::string& relativePath) const;

    /// Commits staged/working changes (`jj describe -m` in jj/colocated repos,
    /// `git add -A && git commit -m` in Git-only repos).
    VcsCommandResult commitOrDescribe(const std::string& message);

    /// Starts a new working-copy change (`jj new -m` when jj is active).
    VcsCommandResult newChange(const std::string& message = {});

    /// Discards local modifications to `relativePath` (`jj restore` or `git checkout --`).
    VcsCommandResult discardFile(const std::string& relativePath);

    /// Full Git Studio operations (staging, branches, stash, commit diff, DAG graph)
    VcsCommandResult stageFile(const std::string& relativePath);
    VcsCommandResult unstageFile(const std::string& relativePath);
    VcsCommandResult stageAll();
    VcsCommandResult unstageAll();
    std::vector<BranchInfo> listBranches() const;
    VcsCommandResult createBranch(const std::string& name);
    VcsCommandResult checkoutBranch(const std::string& name);
    VcsCommandResult stashPush(const std::string& message = {});
    VcsCommandResult stashPop();
    VcsCommandResult jjSquash();
    VcsCommandResult readCommitDiff(const std::string& commitId) const;
    std::vector<LogEntry> readGraphLog(std::size_t maxEntries = 40) const;

    // Pure parsers (unit-tested directly without requiring jj on PATH)
    static std::vector<WorkspaceInfo> parseJjWorkspaces(const std::string& output,
                                                        const std::filesystem::path& repoRoot);
    static std::vector<WorkspaceInfo> parseGitWorktreesPorcelain(const std::string& output);
    static std::vector<StatusEntry> parseGitStatusPorcelain(const std::string& output);
    static std::vector<StatusEntry> parseJjStatus(const std::string& output);
    static std::vector<LogEntry> parseDelimitedLog(const std::string& output);
    static std::vector<LogEntry> parseGitGraphLog(const std::string& output);
    static std::vector<BranchInfo> parseGitBranches(const std::string& output);
    static std::vector<OpLogEntry> parseJjOpLog(const std::string& output);

  private:
    VcsCommandResult runCommand(const std::string& exe,
                                const std::vector<std::string>& args,
                                const std::filesystem::path& cwd) const;
    static WorkspaceRole inferRoleFromName(const std::string& name, bool isPrimary);

    std::filesystem::path root_;
    RepoKind repoKind_ = RepoKind::None;
    std::string jjExe_;
    std::string gitExe_;
    bool jjAvailable_ = false;
    bool gitAvailable_ = true;
};

const char* repoKindLabel(RepoKind kind);
const char* workspaceRoleLabel(WorkspaceRole role);

} // namespace zd::vcs
