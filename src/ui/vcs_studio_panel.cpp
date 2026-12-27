// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ui/vcs_studio_panel.hpp"

#include <imgui.h>

#include <atomic>
#include <chrono>
#include <fstream>
#include <sstream>

namespace zd::ui {

namespace {

std::string readFileText(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

} // namespace

VcsStudioPanel::VcsStudioPanel(zd::vcs::WorkspaceManager& vcs,
                               zd::preservation::PreservationService& preservation)
    : vcs_(vcs), preservation_(preservation) {}

void VcsStudioPanel::setWorkspaceRoot(const std::filesystem::path& root) {
    vcs_.setRepositoryRoot(root);
    refresh();
}

void VcsStudioPanel::setDiffTools(std::filesystem::path diffmanticExe,
                                  std::filesystem::path difftasticExe) {
    diffmanticExe_ = std::move(diffmanticExe);
    difftasticExe_ = std::move(difftasticExe);
}

void VcsStudioPanel::refresh() {
    workspaces_ = vcs_.listWorkspaces();
    status_ = vcs_.readStatus();
    log_ = vcs_.readLog(30);
    opLog_ = vcs_.readOpLog(20);
}

void VcsStudioPanel::openDiffForFile(const std::string& relativePath) {
    activeDiffRelPath_ = relativePath;
    showDiffViewer = true;

    const auto fullPath = vcs_.root() / relativePath;
    const std::string afterText = readFileText(fullPath);
    const auto headRes = vcs_.readHeadFile(relativePath);
    const std::string beforeText = headRes.ok ? headRes.stdoutText : std::string{};

    activeHunks_ = zd::diff::DiffEngine::computeLineDiff(beforeText, afterText);
    activeConflicts_ = zd::diff::DiffEngine::parseConflicts(afterText);
    activeAstDiff_.clear();
    activeDifftasticText_.clear();

    auto makeTempBefore = [&]() {
        static std::atomic<unsigned long> diffTmpSeq{0};
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto tmpBefore = preservation_.historyRoot() /
                               ("zd_diff_before_" + std::to_string(stamp) + "_" +
                                std::to_string(diffTmpSeq.fetch_add(1)) + ".tmp");
        std::filesystem::create_directories(tmpBefore.parent_path());
        std::ofstream out(tmpBefore, std::ios::binary | std::ios::trunc);
        out << beforeText;
        return tmpBefore;
    };

    if (diffMode_ == zd::diff::DiffMode::DiffmanticAst && !diffmanticExe_.empty()) {
        const auto tmpBefore = makeTempBefore();
        std::string err;
        activeAstDiff_ = zd::diff::DiffEngine::runDiffmantic(diffmanticExe_, tmpBefore, fullPath, &err);
        if (!err.empty()) lastMessage_ = err;
        std::error_code ec;
        std::filesystem::remove(tmpBefore, ec);
    } else if (diffMode_ == zd::diff::DiffMode::Difftastic && !difftasticExe_.empty()) {
        const auto tmpBefore = makeTempBefore();
        std::string err;
        activeDifftasticText_ = zd::diff::DiffEngine::runDifftastic(difftasticExe_, tmpBefore, fullPath, &err);
        if (!err.empty()) lastMessage_ = err;
        std::error_code ec;
        std::filesystem::remove(tmpBefore, ec);
    }
}

void VcsStudioPanel::render() {
    if (showStudio) renderStudioWindow();
    if (showDiffViewer) renderDiffWindow();
}

void VcsStudioPanel::renderStudioWindow() {
    ImGui::SetNextWindowPos(ImVec2(32.0f, 84.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(560.0f, 440.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Workspace Studio (jj + Git)", &showStudio)) {
        ImGui::End();
        return;
    }

    ImGui::Text("Mode: %s", zd::vcs::repoKindLabel(vcs_.repoKind()));
    ImGui::SameLine();
    if (ImGui::SmallButton("Refresh")) {
        refresh();
    }
    if (vcs_.repoKind() == zd::vcs::RepoKind::GitOnly) {
        ImGui::SameLine();
        if (vcs_.isJjAvailable()) {
            if (ImGui::SmallButton("Init Colocated jj")) {
                auto r = vcs_.initColocatedJj();
                lastMessage_ = r.ok ? "Initialized colocated jj + Git" : r.stderrText;
                refresh();
            }
        } else {
            ImGui::TextDisabled("(install jj for colocated mode)");
        }
    }
    if (!lastMessage_.empty()) {
        ImGui::TextColored(ImVec4(0.85f, 0.85f, 0.55f, 1.0f), "%s", lastMessage_.c_str());
    }

    if (ImGui::BeginTabBar("zd_vcs_tabs")) {
        if (ImGui::BeginTabItem("Review & Status")) {
            ImGui::Text("Working Copy Changes (%zu)", status_.size());
            for (const auto& st : status_) {
                ImVec4 col = st.conflicted ? ImVec4(1.0f, 0.35f, 0.35f, 1.0f)
                                           : ImVec4(0.80f, 0.90f, 1.0f, 1.0f);
                ImGui::TextColored(col, "[%s] %s", st.code.c_str(), st.path.c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton(("Diff##" + st.path).c_str())) {
                    openDiffForFile(st.path);
                }
                if (onOpenFile_) {
                    ImGui::SameLine();
                    if (ImGui::SmallButton(("Edit##" + st.path).c_str())) {
                        onOpenFile_(vcs_.root() / st.path, 1, 1);
                    }
                }
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Workspaces")) {
            ImGui::Text("Active Workspaces (%zu)", workspaces_.size());
            for (const auto& ws : workspaces_) {
                ImGui::BulletText("%s [%s] (%s)",
                                  ws.name.c_str(),
                                  zd::vcs::workspaceRoleLabel(ws.role),
                                  ws.headRef.c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton(("Open##" + ws.name).c_str())) {
                    if (onOpenWorkspace_) onOpenWorkspace_(ws.path);
                }
                if (!ws.isPrimary) {
                    ImGui::SameLine();
                    if (ImGui::SmallButton(("Forget##" + ws.name).c_str())) {
                        auto r = vcs_.removeWorkspace(ws);
                        lastMessage_ = r.ok ? ("Removed " + ws.name) : r.stderrText;
                        refresh();
                    }
                }
            }

            ImGui::Separator();
            ImGui::Text("Create Isolated Workspace");
            ImGui::InputText("Name", newWsName_, sizeof(newWsName_));
            const char* roles[] = {"Primary", "Feature", "Bugfix", "Agent"};
            ImGui::Combo("Role", &newWsRole_, roles, 4);
            if (ImGui::Button("Create Workspace") && newWsName_[0] != '\0') {
                const auto wsPath = vcs_.root().parent_path() / newWsName_;
                auto r = vcs_.createWorkspace(newWsName_, wsPath, static_cast<zd::vcs::WorkspaceRole>(newWsRole_));
                lastMessage_ = r.ok ? ("Created workspace " + std::string(newWsName_)) : r.stderrText;
                newWsName_[0] = '\0';
                refresh();
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("History")) {
            for (const auto& entry : log_) {
                if (entry.isWorkingCopy) {
                    ImGui::TextColored(ImVec4(0.35f, 0.90f, 0.55f, 1.0f), "@ %s %s (%s)",
                                       entry.id.c_str(), entry.summary.c_str(), entry.author.c_str());
                } else {
                    ImGui::Text("%s %s (%s)", entry.id.c_str(), entry.summary.c_str(), entry.author.c_str());
                }
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Undo / Op Log")) {
            if (vcs_.isJjAvailable()) {
                if (ImGui::Button("Undo Last Operation")) {
                    auto r = vcs_.undoLastOperation();
                    lastMessage_ = r.ok ? "Undid last jj operation" : r.stderrText;
                    refresh();
                }
                ImGui::Separator();
                for (const auto& op : opLog_) {
                    ImGui::Text("%s [%s] %s", op.opId.c_str(), op.timestamp.c_str(), op.description.c_str());
                }
            } else {
                ImGui::TextDisabled("Operation log undo is enabled automatically when Jujutsu (jj) is installed.");
            }
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    ImGui::End();
}

void VcsStudioPanel::renderDiffWindow() {
    ImGui::SetNextWindowPos(ImVec2(604.0f, 84.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(760.0f, 520.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Diff & Merge Viewer", &showDiffViewer)) {
        ImGui::End();
        return;
    }

    ImGui::Text("File: %s", activeDiffRelPath_.empty() ? "(none)" : activeDiffRelPath_.c_str());
    int mode = static_cast<int>(diffMode_);
    if (ImGui::RadioButton("Line Diff", &mode, 0) ||
        ImGui::RadioButton("diffmantic (AST)", &mode, 1) ||
        ImGui::RadioButton("difftastic", &mode, 2)) {
        diffMode_ = static_cast<zd::diff::DiffMode>(mode);
        if (!activeDiffRelPath_.empty()) {
            openDiffForFile(activeDiffRelPath_);
        }
    }

    if (!activeConflicts_.empty()) {
        ImGui::Separator();
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1.0f),
                           "Unresolved Conflicts (%zu) — resolved atomically with WAL backup",
                           activeConflicts_.size());
        for (std::size_t i = 0; i < activeConflicts_.size(); ++i) {
            ImGui::Text("Conflict #%zu (lines %d-%d)",
                        i + 1,
                        activeConflicts_[i].startLine + 1,
                        activeConflicts_[i].endLine);
            ImGui::SameLine();
            const auto fullPath = vcs_.root() / activeDiffRelPath_;
            if (ImGui::SmallButton(("Ours##c" + std::to_string(i)).c_str())) {
                auto r = zd::diff::DiffEngine::resolveConflictAtomic(
                    fullPath, i, zd::diff::ConflictResolution::Ours, preservation_);
                lastMessage_ = r.ok ? "Resolved conflict (Ours)" : r.error;
                openDiffForFile(activeDiffRelPath_);
                refresh();
                break;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton(("Theirs##c" + std::to_string(i)).c_str())) {
                auto r = zd::diff::DiffEngine::resolveConflictAtomic(
                    fullPath, i, zd::diff::ConflictResolution::Theirs, preservation_);
                lastMessage_ = r.ok ? "Resolved conflict (Theirs)" : r.error;
                openDiffForFile(activeDiffRelPath_);
                refresh();
                break;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton(("Both##c" + std::to_string(i)).c_str())) {
                auto r = zd::diff::DiffEngine::resolveConflictAtomic(
                    fullPath, i, zd::diff::ConflictResolution::Both, preservation_);
                lastMessage_ = r.ok ? "Resolved conflict (Both)" : r.error;
                openDiffForFile(activeDiffRelPath_);
                refresh();
                break;
            }
        }
    }

    ImGui::Separator();
    if (ImGui::BeginChild("zd_diff_body", ImVec2(0, 0), true)) {
        if (diffMode_ == zd::diff::DiffMode::LineDiff) {
            for (const auto& h : activeHunks_) {
                ImGui::TextColored(ImVec4(0.55f, 0.75f, 1.0f, 1.0f),
                                   "@@ -%d,%d +%d,%d @@", h.oldStart, h.oldCount, h.newStart, h.newCount);
                for (const auto& line : h.lines) {
                    if (line.kind == zd::diff::DiffLineKind::Added) {
                        ImGui::TextColored(ImVec4(0.40f, 0.90f, 0.45f, 1.0f), "+ %s", line.text.c_str());
                    } else if (line.kind == zd::diff::DiffLineKind::Removed) {
                        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f), "- %s", line.text.c_str());
                    } else {
                        ImGui::TextUnformatted(("  " + line.text).c_str());
                    }
                }
            }
            if (activeHunks_.empty() && !activeDiffRelPath_.empty()) {
                ImGui::TextDisabled("No line differences.");
            }
        } else if (diffMode_ == zd::diff::DiffMode::DiffmanticAst) {
            if (diffmanticExe_.empty()) {
                ImGui::TextDisabled("diffmantic CLI not found on PATH.");
            } else {
                for (const auto& e : activeAstDiff_) {
                    ImGui::BulletText("[%s] %s (%s) %d -> %d %s",
                                      zd::diff::astChangeKindLabel(e.kind),
                                      e.symbol.c_str(),
                                      e.nodeType.c_str(),
                                      e.oldLine,
                                      e.newLine,
                                      e.detail.c_str());
                }
            }
        } else if (diffMode_ == zd::diff::DiffMode::Difftastic) {
            if (difftasticExe_.empty()) {
                ImGui::TextDisabled("difftastic CLI not found on PATH.");
            } else {
                ImGui::TextUnformatted(activeDifftasticText_.c_str());
            }
        }
    }
    ImGui::EndChild();

    ImGui::End();
}

} // namespace zd::ui
