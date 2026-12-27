// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "diff/diff_engine.hpp"
#include "preservation/preservation_service.hpp"
#include "vcs/workspace_manager.hpp"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace zd::ui {

/// Phase 2 Workspace Studio & Review panel:
/// - Colocated Jujutsu (`jj`) + Git status, log, and operation-log undo timeline
/// - Parallel isolated workspaces (`Primary` / `Feature` / `Bugfix` / `Agent`)
/// - Multi-mode Diff Viewer (Line Diff, `diffmantic` AST JSON, `difftastic`) + 3-way conflict resolution
class VcsStudioPanel {
  public:
    using WorkspaceOpenCallback = std::function<void(const std::filesystem::path& path)>;
    using OpenFileCallback = std::function<void(const std::filesystem::path& file, int line1, int col1)>;

    VcsStudioPanel(zd::vcs::WorkspaceManager& vcs,
                   zd::preservation::PreservationService& preservation);

    void setWorkspaceRoot(const std::filesystem::path& root);
    void setDiffTools(std::filesystem::path diffmanticExe, std::filesystem::path difftasticExe);
    void setOnOpenWorkspace(WorkspaceOpenCallback cb) { onOpenWorkspace_ = std::move(cb); }
    void setOnOpenFile(OpenFileCallback cb) { onOpenFile_ = std::move(cb); }
    void refresh();
    void render();

    bool showStudio = false;
    bool showDiffViewer = false;

  private:
    void openDiffForFile(const std::string& relativePath);
    void renderStudioWindow();
    void renderDiffWindow();

    zd::vcs::WorkspaceManager& vcs_;
    zd::preservation::PreservationService& preservation_;
    WorkspaceOpenCallback onOpenWorkspace_;
    OpenFileCallback onOpenFile_;

    std::filesystem::path diffmanticExe_;
    std::filesystem::path difftasticExe_;

    std::vector<zd::vcs::WorkspaceInfo> workspaces_;
    std::vector<zd::vcs::StatusEntry> status_;
    std::vector<zd::vcs::LogEntry> log_;
    std::vector<zd::vcs::OpLogEntry> opLog_;

    char newWsName_[128]{};
    int newWsRole_ = 1; // Feature default
    std::string lastMessage_;

    // Diff viewer state
    zd::diff::DiffMode diffMode_ = zd::diff::DiffMode::LineDiff;
    std::string activeDiffRelPath_;
    std::vector<zd::diff::DiffHunk> activeHunks_;
    std::vector<zd::diff::ConflictBlock> activeConflicts_;
    std::vector<zd::diff::AstDiffEntry> activeAstDiff_;
    std::string activeDifftasticText_;
};

} // namespace zd::ui
