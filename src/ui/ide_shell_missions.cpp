// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ai/secret_vault.hpp"
#include "extensions/mission_runner.hpp"
#include "ui/ide_shell.hpp"
#include "ui/ide_shell_internal.hpp"
#include "ui/theme.hpp"
#include "workbench.h"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>

namespace zd::ui {

void IdeShell::openNewMissionWithGoal(const std::string& title,
                                      const std::string& goalPrompt,
                                      const std::string& seedRelFile) {
    std::snprintf(missionTitleBuf_, sizeof(missionTitleBuf_), "%s", title.c_str());
    std::snprintf(missionPromptBuf_, sizeof(missionPromptBuf_), "%s", goalPrompt.c_str());
    std::snprintf(missionSeedFilesBuf_, sizeof(missionSeedFilesBuf_), "%s", seedRelFile.c_str());
    showMissionsModal_ = true;
}

void IdeShell::launchMissionFromUi() {
    if (workspaceRoot_.empty()) {
        pushToast("Open a workspace first to launch an isolated mission", ToastKind::Warning);
        return;
    }
    const std::string title = missionTitleBuf_[0] ? missionTitleBuf_ : "Agent Mission";
    const std::string prompt = missionPromptBuf_;
    if (prompt.empty()) {
        pushToast("Enter a task description for the mission", ToastKind::Warning);
        return;
    }
    const auto route = aiRouter_.selectForTask(zd::ai::TaskKind::MultiFileRefactor, preferLocal_);
    if (!route) {
        pushToast("Configure an AI provider in AI Keys Vault first", ToastKind::Warning);
        return;
    }
    const zd::ai::ProviderConfig* prov = nullptr;
    for (const auto& p : aiRouter_.providers()) {
        if (p.id == route->providerId) {
            prov = &p;
            break;
        }
    }
    if (!prov) {
        pushToast("Selected AI provider not found", ToastKind::Error);
        return;
    }

    zd::extensions::MissionRunConfig cfg;
    cfg.primaryRoot = workspaceRoot_;
    {
        std::error_code relEc;
        cfg.buildSubdir = std::filesystem::relative(cmake_.activeBuildDir(), workspaceRoot_, relEc);
        if (relEc) cfg.buildSubdir.clear();
    }
    if (cfg.buildSubdir.empty() || cfg.buildSubdir.generic_string().find("..") == 0) {
        cfg.buildSubdir = "build/win-x64-debug";
    }
    cfg.cmakeExe = toolchain_.cmake.found ? toolchain_.cmake.path.string() : "cmake";
    cfg.ctestExe = toolchain_.ctest.found ? toolchain_.ctest.path.string() : "ctest";
    if (!cmake_.presets().empty()) {
        const int idx = std::clamp(selectedPresetIndex_, 0, static_cast<int>(cmake_.presets().size()) - 1);
        cfg.configurePreset = cmake_.presets()[idx].profile.configurePreset;
    }
    cfg.provider = *prov;
    cfg.model = route->model;
    cfg.apiKey = zd::ai::SecretVault::loadApiKey(prov->id);
    cfg.endpointOverride = zd::ai::SecretVault::loadEndpointOverride(prov->id);
    cfg.maxRepairRounds = std::clamp(missionMaxRounds_, 1, 12);

    // Split comma-separated seed files
    std::string seeds = missionSeedFilesBuf_;
    std::size_t pos = 0;
    while (pos < seeds.size()) {
        auto comma = seeds.find(',', pos);
        if (comma == std::string::npos) comma = seeds.size();
        std::string tok = seeds.substr(pos, comma - pos);
        while (!tok.empty() && (tok.front() == ' ' || tok.front() == '\t')) tok.erase(tok.begin());
        while (!tok.empty() && (tok.back() == ' ' || tok.back() == '\t')) tok.pop_back();
        if (!tok.empty()) cfg.contextFiles.push_back(tok);
        pos = comma + 1;
    }

    const std::string id = missionRunner_.enqueueMission(title, prompt, prov->id, route->model,
                                                         cfg.maxRepairRounds, &pulse_);
    const auto missionFile = workspaceRoot_ / ".zerodeaths" / "missions.json";
    std::string err;
    missionRunner_.saveToFile(missionFile, preservation_, opCoordinator_, &pulse_, &err);
    activeMissionFutures_.push_back(std::async(std::launch::async, [this, id, cfg, missionFile]() {
        bool ok = false;
        try {
            ok = missionRunner_.executeMission(id, cfg, vcs_, preservation_, opCoordinator_, &pulse_);
        } catch (const std::exception&) {
            ok = false;
        } catch (...) {
            ok = false;
        }
        try {
            std::string serr;
            missionRunner_.saveToFile(missionFile, preservation_, opCoordinator_, &pulse_, &serr);
        } catch (...) {
        }
        return ok;
    }));
    missionTitleBuf_[0] = '\0';
    missionPromptBuf_[0] = '\0';
    pushToast("Launched isolated mission: " + title + " (" + id + ")", ToastKind::Success);
}

void IdeShell::tickMissions() {
    for (auto it = activeMissionFutures_.begin(); it != activeMissionFutures_.end(); ) {
        if (it->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try {
                (void)it->get();
            } catch (...) {
                // Worker exception already captured in mission log/state.
            }
            it = activeMissionFutures_.erase(it);
            refreshVcs();
        } else {
            ++it;
        }
    }
}

void IdeShell::renderMissionsModal() {
    if (!showMissionsModal_) return;
    drawModalBackdrop(0.54f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz = shell_internal::clampModalSize(960.0f, 650.0f);
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);
    if (!ImGui::Begin("Autonomous Agent Worktree Missions (zd.ai.missions)", &showMissionsModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kCrimson);

    // Composer card
    if (ImGui::CollapsingHeader("New Isolated Mission (Edit -> Build -> Test -> Self-Heal)",
                                ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::SetNextItemWidth(260.0f);
        ImGui::InputTextWithHint("##ms_title", "Mission title...", missionTitleBuf_, sizeof(missionTitleBuf_));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-180.0f);
        ImGui::InputTextWithHint("##ms_seeds", "Seed files (comma-separated rel paths)...",
                                 missionSeedFilesBuf_, sizeof(missionSeedFilesBuf_));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(86.0f);
        ImGui::SliderInt("Rounds", &missionMaxRounds_, 1, 12);

        ImGui::InputTextMultiline("##ms_prompt", missionPromptBuf_, sizeof(missionPromptBuf_),
                                  ImVec2(-1.0f, 62.0f));

        if (ImGui::SmallButton("From Build Error")) {
            const auto probs = collectAllProblems();
            for (const auto& d : probs) {
                if (d.severity == "error") {
                    std::error_code ec;
                    const auto rel = workspaceRoot_.empty()
                        ? std::filesystem::path(d.file).filename()
                        : std::filesystem::relative(d.file, workspaceRoot_, ec);
                    openNewMissionWithGoal("Fix compiler error",
                                           "Fix compiler error in " + rel.generic_string() + ":" +
                                               std::to_string(d.line) + " — " + d.message,
                                           rel.generic_string());
                    break;
                }
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("From Failing Test")) {
            for (const auto& t : ctestResults_) {
                if (!t.passed) {
                    openNewMissionWithGoal("Fix test: " + t.name,
                                           "Investigate and fix failing CTest '" + t.name + "': " +
                                               t.failureMessage,
                                           "");
                    break;
                }
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Use Active File")) {
            if (auto* api = workbench_.activeApi(); api && api->hasPath() && !workspaceRoot_.empty()) {
                std::error_code ec;
                const auto rel = std::filesystem::relative(api->path(), workspaceRoot_, ec);
                std::snprintf(missionSeedFilesBuf_, sizeof(missionSeedFilesBuf_), "%s",
                              rel.generic_string().c_str());
            }
        }
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76f, 0.20f, 0.26f, 0.96f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88f, 0.28f, 0.34f, 1.0f));
        if (ImGui::Button("Launch Isolated Mission")) launchMissionFromUi();
        ImGui::PopStyleColor(2);
    }

    ImGui::Separator();
    const auto list = missionRunner_.missions();
    ImGui::TextDisabled("%zu mission(s)  •  %zu active worker(s)", list.size(), activeMissionFutures_.size());
    ImGui::SameLine();
    if (ImGui::SmallButton("Open Architecture Map")) {
        showMissionsModal_ = false;
        openArchMapCanvas();
    }

    if (beginHiddenScroll("##zd_missions_list", ImVec2(0, 0), false)) {
        if (list.empty()) {
            ImGui::TextDisabled("No missions yet. Describe a task above to spawn an isolated jj/Git Agent worktree.");
        }
        for (int i = static_cast<int>(list.size()) - 1; i >= 0; --i) {
            const auto& m = list[static_cast<std::size_t>(i)];
            ImGui::PushID(m.id.c_str());
            ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.085f, 0.105f, 0.145f, 0.96f));
            if (ImGui::BeginChild("##mcard", ImVec2(-1.0f, 0.0f),
                                  ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY)) {
                const bool okState = (m.status == zd::extensions::MissionStatus::ReadyForReview && m.buildPassed && m.testsPassed) ||
                                     (m.status == zd::extensions::MissionStatus::Applied);
                const bool failState = (m.status == zd::extensions::MissionStatus::Failed ||
                                        m.status == zd::extensions::MissionStatus::Cancelled);
                const ImVec4 stCol = okState ? palette::emeraldVec()
                                   : failState ? palette::crimsonVec()
                                   : palette::goldVec();
                ImGui::TextColored(stCol, "[%s]", zd::extensions::MissionRunner::statusLabel(m.status));
                ImGui::SameLine();
                ImGui::TextColored(palette::ivoryVec(), "%s", m.title.c_str());
                ImGui::SameLine();
                ImGui::TextDisabled("(%s  •  Round %d/%d  •  %s)", m.id.c_str(),
                                    m.currentRound, m.maxRepairRounds, m.modelName.c_str());

                ImGui::TextWrapped("%s", m.prompt.c_str());
                ImGui::TextColored(m.buildPassed ? palette::emeraldVec() : palette::ashVec(),
                                   "Build: %s", m.buildPassed ? "PASS" : "—");
                ImGui::SameLine();
                ImGui::TextColored(m.testsPassed ? palette::emeraldVec() : palette::ashVec(),
                                   "  Tests: %s (%d/%d)", m.testsPassed ? "PASS" : "—",
                                   m.testsPassedCount, m.testsPassedCount + m.testsFailedCount);
                ImGui::SameLine();
                ImGui::TextDisabled("  Files: %zu", m.touchedFiles.size());

                if (!m.lastError.empty()) {
                    ImGui::TextColored(palette::crimsonVec(), "Error: %s", m.lastError.c_str());
                }

                // Controls
                const bool active = !zd::extensions::MissionRunner::isTerminal(m.status);
                if (active && ImGui::SmallButton("Cancel")) {
                    missionRunner_.requestCancel(m.id);
                    pushToast("Cancellation requested for " + m.id, ToastKind::Warning);
                }
                if (!m.touchedFiles.empty()) {
                    if (active) ImGui::SameLine();
                    if (ImGui::SmallButton("Review Patch (Diff Canvas)")) {
                        auto docs = missionRunner_.collectMissionDiffs(m.id, workspaceRoot_);
                        if (!docs.empty()) {
                            diffCanvasTitle_ = "Mission Review: " + m.title;
                            diffCanvasDocs_ = std::move(docs);
                            diffCanvasSelectedIdx_ = 0;
                            diffCanvasShowAll_ = true;
                            showMissionsModal_ = false;
                            showDiffCanvas_ = true;
                        } else {
                            pushToast("No diff hunks produced yet", ToastKind::Info);
                        }
                    }
                }
                if (m.status == zd::extensions::MissionStatus::ReadyForReview) {
                    ImGui::SameLine();
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.54f, 0.34f, 0.96f));
                    if (ImGui::SmallButton("Apply to Primary (WAL)")) {
                        std::string err;
                        if (missionRunner_.applyMissionToPrimary(m.id, workspaceRoot_, preservation_,
                                                                 opCoordinator_, &pulse_, &err)) {
                            missionRunner_.saveToFile(workspaceRoot_ / ".zerodeaths" / "missions.json",
                                                      preservation_, opCoordinator_, &pulse_, &err);
                            refreshWorkspaceFileCache();
                            refreshVcs();
                            pushToast("Applied mission patch atomically (WAL backups saved)", ToastKind::Success);
                        } else {
                            pushToast("Apply failed: " + err, ToastKind::Error);
                        }
                    }
                    ImGui::PopStyleColor();
                }
                if (m.status == zd::extensions::MissionStatus::ReadyForReview ||
                    m.status == zd::extensions::MissionStatus::Failed ||
                    m.status == zd::extensions::MissionStatus::Cancelled) {
                    ImGui::SameLine();
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.58f, 0.16f, 0.20f, 0.92f));
                    if (ImGui::SmallButton("Discard Worktree")) {
                        std::string err;
                        missionRunner_.discardMission(m.id, vcs_, opCoordinator_, &pulse_, &err);
                        missionRunner_.saveToFile(workspaceRoot_ / ".zerodeaths" / "missions.json",
                                                  preservation_, opCoordinator_, &pulse_, &err);
                        refreshVcs();
                        pushToast("Discarded mission worktree " + m.id, ToastKind::Info);
                    }
                    ImGui::PopStyleColor();
                }

                if (!m.auditLog.empty() && ImGui::TreeNode(("Audit Log (" + std::to_string(m.auditLog.size()) + ")").c_str())) {
                    for (const auto& entry : m.auditLog) {
                        ImGui::TextColored(entry.ok ? palette::emeraldVec() : palette::goldVec(),
                                           "[%s] %s", entry.stage.c_str(), entry.summary.c_str());
                        if (!entry.detail.empty()) {
                            ImGui::TextDisabled("    %s", entry.detail.c_str());
                        }
                    }
                    ImGui::TreePop();
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
            ImGui::Spacing();
            ImGui::PopID();
        }
    }
    endHiddenScroll();
    ImGui::End();
}

} // namespace zd::ui
