// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "core/version.hpp"
#include "ui/ide_panels.hpp"

#include "workbench.h"

#include <imgui.h>

#include <algorithm>
#include <cstring>

namespace zd::ui {

namespace {

const char* stateLabel(zd::process::SessionState s) {
    switch (s) {
    case zd::process::SessionState::Starting: return "starting";
    case zd::process::SessionState::Running: return "running";
    case zd::process::SessionState::Exited: return "exited";
    case zd::process::SessionState::FailedToStart: return "failed";
    }
    return "unknown";
}

} // namespace

IdePanels::IdePanels(Workbench& workbench,
                     zd::process::SessionManager& sessions,
                     zd::build::CMakeProjectProvider& cmakeProvider,
                     zd::preservation::PreservationService& preservation,
                     zd::debug::DapClient& dap,
                     zd::vcs::WorkspaceManager& vcs,
                     zd::intel::AstGrepClient& astGrep,
                     zd::intel::ScipIndex& scip,
                     zd::ai::ModelRouter& aiRouter,
                     zd::ai::McpRouter& mcp,
                     zd::ai::AcpSessionManager& acp,
                     zd::ext::PluginRegistry& plugins)
    : workbench_(workbench),
      sessions_(sessions),
      cmake_(cmakeProvider),
      preservation_(preservation),
      dap_(dap),
      vcs_(vcs),
      vcsPanel_(vcs, preservation),
      astGrep_(astGrep),
      qualityPanel_(astGrep, scip, preservation, sessions),
      aiPanel_(aiRouter, mcp, acp, vcs),
      extrasPanel_(plugins),
      plugins_(plugins) {
    vcsPanel_.setOnOpenWorkspace([this](const std::filesystem::path& path) {
        setWorkspaceRoot(path);
        plugins_.emitHook({"onProjectOpen", path.string()});
    });
    auto openLoc = [this](const std::filesystem::path& file, int line1, int col1) {
        openFileAtLocation(file, line1, col1);
    };
    vcsPanel_.setOnOpenFile(openLoc);
    qualityPanel_.setOnOpenLocation(openLoc);
    refreshToolchain();
    dap_.setEventCallback([this](const std::string& eventName, const nlohmann::json& body) {
        std::string line = "[DAP event] " + eventName;
        if (body.contains("reason") && body["reason"].is_string()) {
            line += " (" + body["reason"].get<std::string>() + ")";
        }
        std::lock_guard<std::mutex> lock(dapEventsMutex_);
        dapEvents_.push_back(std::move(line));
        if (dapEvents_.size() > 200) {
            dapEvents_.erase(dapEvents_.begin());
        }
    });
}

void IdePanels::openFileAtLocation(const std::filesystem::path& file, int line1, int col1) {
    if (!workbench_.fileExplorer || file.empty()) {
        return;
    }
    std::filesystem::path resolved = file;
    if (resolved.is_relative() && !workspaceRoot_.empty()) {
        resolved = (workspaceRoot_ / resolved).lexically_normal();
    }
    const int row0 = std::max(0, line1 - 1);
    const int col0 = std::max(0, col1 - 1);
    workbench_.fileExplorer->loadFileContent(resolved.string(), [this, row0, col0]() {
        if (auto* api = workbench_.activeApi()) {
            api->requestCursorCenter(row0, col0);
            api->requestFocus();
        }
    });
    statusMessage_ = "Opened " + resolved.filename().string() + ":" + std::to_string(line1);
}

void IdePanels::pollBackgroundState() {
    // Auto-refresh CMake File API + .clangd when a configure/build session finishes
    const auto cfgSid = cmake_.lastConfigureSessionId();
    if (cfgSid != 0 && cfgSid != lastHandledConfigureSid_) {
        const auto snap = sessions_.snapshot(cfgSid);
        if (snap.state == zd::process::SessionState::Exited) {
            lastHandledConfigureSid_ = cfgSid;
            if (snap.exitCode == 0 && !cmake_.activeBuildDir().empty()) {
                std::string err;
                cmake_.loadFileApiReply(cmake_.activeBuildDir(), err);
                if (auto cdb = cmake_.compilationDatabase()) {
                    std::string msg;
                    zd::lsp::ensureClangdConfig(workspaceRoot_, cdb->parent_path(), msg);
                }
                statusMessage_ = "Configure complete — targets & .clangd refreshed";
            } else {
                statusMessage_ = "Configure exited with code " + std::to_string(snap.exitCode);
            }
            plugins_.emitHook({"onBuildComplete", "configure:" + std::to_string(snap.exitCode)});
        }
    }

    const auto bldSid = cmake_.lastBuildSessionId();
    if (bldSid != 0 && bldSid != lastHandledBuildSid_) {
        const auto snap = sessions_.snapshot(bldSid);
        if (snap.state == zd::process::SessionState::Exited) {
            lastHandledBuildSid_ = bldSid;
            statusMessage_ = (snap.exitCode == 0)
                                 ? "Build succeeded"
                                 : ("Build failed (exit " + std::to_string(snap.exitCode) + ")");
            vcsPanel_.refresh();
            plugins_.emitHook({"onBuildComplete", "build:" + std::to_string(snap.exitCode)});
        }
    }
}

void IdePanels::refreshToolchain() {
    toolchain_ = zd::lsp::discoverToolchain();
    const std::string cmakeExe = toolchain_.cmake.found ? toolchain_.cmake.path.string() : "cmake";
    const std::string ctestExe = toolchain_.ctest.found ? toolchain_.ctest.path.string() : "ctest";
    cmake_.setToolExecutables(cmakeExe, ctestExe);

    const std::string jjExe = toolchain_.jj.found ? toolchain_.jj.path.string() : "jj";
    const std::string gitExe = toolchain_.git.found ? toolchain_.git.path.string() : "git";
    vcs_.setTools(jjExe, gitExe, toolchain_.jj.found, toolchain_.git.found);

    vcsPanel_.setDiffTools(
        toolchain_.diffmantic.found ? toolchain_.diffmantic.path : std::filesystem::path{},
        toolchain_.difftastic.found ? toolchain_.difftastic.path : std::filesystem::path{});
    if (toolchain_.astGrep.found) {
        astGrep_.setExecutable(toolchain_.astGrep.path);
    }
    if (toolchain_.tracyCapture.found) {
        qualityPanel_.setTracyCaptureExe(toolchain_.tracyCapture.path);
    }
}

void IdePanels::setWorkspaceRoot(const std::filesystem::path& root) {
    workspaceRoot_ = root;
    preservation_.setHistoryRoot(root / ".zerodeaths" / "history");
    vcsPanel_.setWorkspaceRoot(root);
    qualityPanel_.setWorkspaceRoot(root);
    extrasPanel_.setWorkspaceRoot(root);
    if (cmake_.discover(root)) {
        statusMessage_ = "Discovered CMake project at " + root.string();
        if (auto cdb = cmake_.compilationDatabase()) {
            std::string msg;
            zd::lsp::ensureClangdConfig(root, cdb->parent_path(), msg);
        }
    }
}

void IdePanels::render() {
    renderMenuBar();
    if (showBuild) renderBuildPanel();
    if (showSessions) renderSessionsPanel();
    if (showDiagnostics) renderDiagnosticsPanel();
    if (showDebug) renderDebugPanel();
    if (showToolchain) renderToolchainPanel();
    vcsPanel_.render();
    qualityPanel_.render();
    aiPanel_.render();
    extrasPanel_.render();
    renderAboutModal();
}

void IdePanels::renderMenuBar() {
    ImGuiViewport* vp = ImGui::GetMainViewport();
#ifdef _WIN32
    // Sit neatly beneath Ned's custom Windows caption strip instead of colliding at y=0
    const float topBarY = std::max(ImGui::GetFontSize() * 1.7f, 28.0f);
#else
    const float topBarY = 0.0f;
#endif
    const float barH = std::max(ImGui::GetFontSize() * 1.65f, 26.0f);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x, vp->Pos.y + topBarY));
    ImGui::SetNextWindowSize(ImVec2(vp->Size.x, barH));
    ImGui::SetNextWindowViewport(vp->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 3.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.070f, 0.086f, 0.118f, 1.00f));

    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_MenuBar;

    if (ImGui::Begin("##zd_menu_strip", nullptr, flags)) {
        if (ImGui::BeginMenuBar()) {
            if (ImGui::BeginMenu("Zero Deaths")) {
                if (showWelcomePtr) {
                    ImGui::MenuItem("Welcome Screen", nullptr, showWelcomePtr);
                    ImGui::Separator();
                }
                ImGui::MenuItem("Build & Targets", nullptr, &showBuild);
                ImGui::MenuItem("Sessions / Output", nullptr, &showSessions);
                ImGui::MenuItem("Workspace Studio (jj + Git)", nullptr, &vcsPanel_.showStudio);
                ImGui::MenuItem("Diff & Merge Viewer", nullptr, &vcsPanel_.showDiffViewer);
                ImGui::MenuItem("Intelligence, Profiling & Tests", nullptr, &qualityPanel_.showPanel);
                ImGui::MenuItem("AI Agents (ACP / MCP)", nullptr, &aiPanel_.showPanel);
                ImGui::MenuItem("Extensions, Docs & Extras", nullptr, &extrasPanel_.showPanel);
                ImGui::MenuItem("Diagnostics & History", nullptr, &showDiagnostics);
                ImGui::MenuItem("Debug (lldb-dap)", nullptr, &showDebug);
                ImGui::MenuItem("Toolchain Status", nullptr, &showToolchain);
                ImGui::Separator();
                if (ImGui::MenuItem("Rescan Project & Toolchain")) {
                    refreshToolchain();
                    if (!workspaceRoot_.empty()) {
                        setWorkspaceRoot(workspaceRoot_);
                    }
                }
                ImGui::MenuItem("About Zero Deaths", nullptr, &showAbout);
                ImGui::EndMenu();
            }
            if (!statusMessage_.empty()) {
                ImGui::Separator();
                ImGui::TextDisabled("%s", statusMessage_.c_str());
            }
            ImGui::EndMenuBar();
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
}

void IdePanels::renderAboutModal() {
    if (!showAbout) {
        return;
    }
    if (!ImGui::Begin("About Zero Deaths", &showAbout, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::End();
        return;
    }
    if (logoTexture != 0) {
        ImGui::Image(static_cast<ImTextureID>(static_cast<intptr_t>(logoTexture)), ImVec2(72.0f, 72.0f));
        ImGui::SameLine();
    }
    ImGui::BeginGroup();
    ImGui::Text("Zero Deaths C/C++ IDE");
    ImGui::TextDisabled("Version " ZD_APP_VERSION "  •  All Rights Reserved (see LICENSE)");
    ImGui::Spacing();
    ImGui::TextWrapped("Built on Ned (MIT), Dear ImGui (MIT), Tree-sitter (MIT), "
                       "LLVM/clangd/lldb-dap (Apache-2.0 WITH LLVM-exception), "
                       "CMake, Ninja, and colocated Jujutsu (jj) + Git.");
    ImGui::TextDisabled("See NOTICE and THIRD_PARTY_NOTICES.md for full attribution.");
    ImGui::EndGroup();
    ImGui::End();
}

void IdePanels::renderBuildPanel() {
    ImGui::SetNextWindowPos(ImVec2(24.0f, 76.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(420.0f, 360.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Build & Targets", &showBuild)) {
        ImGui::End();
        return;
    }

    const auto& presets = cmake_.presets();
    if (!presets.empty()) {
        if (selectedPresetIndex_ >= static_cast<int>(presets.size())) {
            selectedPresetIndex_ = 0;
        }
        const char* preview = presets[selectedPresetIndex_].displayName.c_str();
        if (ImGui::BeginCombo("Preset", preview)) {
            for (int i = 0; i < static_cast<int>(presets.size()); ++i) {
                const bool selected = (i == selectedPresetIndex_);
                if (ImGui::Selectable(presets[i].displayName.c_str(), selected)) {
                    selectedPresetIndex_ = i;
                    cmake_.setActivePreset(presets[i].profile.configurePreset);
                }
                if (selected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        const auto& activeProfile = presets[selectedPresetIndex_].profile;
        if (activeProfile.usesSanitizers) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(0.95f, 0.75f, 0.25f, 1.0f), "[Sanitizer]");
        }

        if (ImGui::Button("Configure")) {
            auto res = cmake_.configure(activeProfile);
            statusMessage_ = res.message;
        }
        ImGui::SameLine();
        if (ImGui::Button("Build")) {
            zd::core::BuildRequest req;
            req.profile = activeProfile;
            auto h = cmake_.build(req);
            selectedSessionId_ = h.sessionId;
            showSessions = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Clean")) {
            auto h = cmake_.clean(activeProfile);
            selectedSessionId_ = h.sessionId;
            showSessions = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Test")) {
            zd::core::TestRequest req;
            req.profile = activeProfile;
            auto h = cmake_.test(req);
            selectedSessionId_ = h.sessionId;
            showSessions = true;
        }
    } else {
        ImGui::TextDisabled("No CMakePresets.json discovered in workspace.");
    }

    if (auto cdb = cmake_.compilationDatabase()) {
        ImGui::Text("compile_commands.json: %s", cdb->generic_string().c_str());
    } else {
        ImGui::TextDisabled("compile_commands.json: not found");
    }

    ImGui::Separator();
    ImGui::Text("Targets (%zu)", cmake_.targets().size());
    const auto targets = cmake_.targets();
    for (int i = 0; i < static_cast<int>(targets.size()); ++i) {
        const auto& t = targets[i];
        const std::string label = t.name + " [" + t.type + "]";
        if (ImGui::Selectable(label.c_str(), selectedTargetIndex_ == i)) {
            selectedTargetIndex_ = i;
        }
    }

    ImGui::End();
}

void IdePanels::renderSessionsPanel() {
    ImGui::SetNextWindowPos(ImVec2(24.0f, 448.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(760.0f, 300.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Sessions / Output", &showSessions)) {
        ImGui::End();
        return;
    }

    if (ImGui::Button("New Shell")) {
        auto profiles = zd::process::SessionManager::discoverShellProfiles();
        if (!profiles.empty()) {
            zd::process::SessionLaunchSpec spec;
            spec.label = profiles[0].name;
            spec.kind = zd::process::SessionKind::Shell;
            spec.executable = profiles[0].executable;
            spec.args = profiles[0].args;
            spec.workingDirectory = workspaceRoot_;
            spec.usePseudoConsole = true;
            selectedSessionId_ = sessions_.start(spec);
        }
    }

    const auto list = sessions_.listSnapshots();
    if (!list.empty()) {
        ImGui::Separator();
        for (const auto& s : list) {
            std::string btn = "#" + std::to_string(s.id) + " " + s.label + " (" + stateLabel(s.state) + ")";
            if (ImGui::Selectable(btn.c_str(), s.id == selectedSessionId_)) {
                selectedSessionId_ = s.id;
            }
        }

        if (selectedSessionId_ != 0) {
            auto snap = sessions_.snapshot(selectedSessionId_);
            ImGui::Separator();
            ImGui::Text("Session #%llu | PID %u | %s | exit=%d",
                        static_cast<unsigned long long>(snap.id),
                        snap.pid,
                        stateLabel(snap.state),
                        snap.exitCode);
            if (snap.state == zd::process::SessionState::Running) {
                ImGui::SameLine();
                if (ImGui::SmallButton("Kill")) {
                    sessions_.terminate(snap.id);
                }
            }
            if (ImGui::BeginChild("zd_session_scrollback", ImVec2(0, -32.0f), true)) {
                for (const auto& line : snap.lines) {
                    ImGui::TextUnformatted(line.c_str());
                }
                if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
                    ImGui::SetScrollHereY(1.0f);
                }
            }
            ImGui::EndChild();

            if (snap.state == zd::process::SessionState::Running) {
                ImGui::SetNextItemWidth(-60.0f);
                if (ImGui::InputText("##zd_stdin", sessionInputBuf_, sizeof(sessionInputBuf_),
                                     ImGuiInputTextFlags_EnterReturnsTrue)) {
                    sessions_.writeInput(snap.id, std::string(sessionInputBuf_) + "\n");
                    sessionInputBuf_[0] = '\0';
                }
                ImGui::SameLine();
                if (ImGui::Button("Send")) {
                    sessions_.writeInput(snap.id, std::string(sessionInputBuf_) + "\n");
                    sessionInputBuf_[0] = '\0';
                }
            }
        }
    } else {
        ImGui::TextDisabled("No active or historical sessions.");
    }

    ImGui::End();
}

void IdePanels::renderDiagnosticsPanel() {
    ImGui::SetNextWindowPos(ImVec2(460.0f, 76.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(640.0f, 360.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Diagnostics & History", &showDiagnostics)) {
        ImGui::End();
        return;
    }

    const auto& diags = cmake_.diagnostics();
    ImGui::Text("Build Diagnostics (%zu) — click to jump in editor", diags.size());
    for (std::size_t i = 0; i < diags.size(); ++i) {
        const auto& d = diags[i];
        ImVec4 col = (d.severity == "error") ? ImVec4(1.0f, 0.35f, 0.35f, 1.0f)
                   : (d.severity == "warning") ? ImVec4(0.95f, 0.80f, 0.30f, 1.0f)
                                               : ImVec4(0.75f, 0.85f, 1.0f, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_Text, col);
        const std::string label = "[" + d.severity + "] " + d.file + ":" +
                                  std::to_string(d.line) + ":" + std::to_string(d.column) +
                                  " " + d.code + " " + d.message + "##diag" + std::to_string(i);
        if (ImGui::Selectable(label.c_str()) && workbench_.fileExplorer) {
            std::filesystem::path resolved = d.file;
            if (resolved.is_relative() && !workspaceRoot_.empty()) {
                resolved = (workspaceRoot_ / resolved).lexically_normal();
            }
            const int row0 = std::max(0, d.line - 1);
            const int col0 = std::max(0, d.column - 1);
            workbench_.fileExplorer->loadFileContent(resolved.string(), [this, row0, col0]() {
                if (auto* api = workbench_.activeApi()) {
                    api->requestCursorCenter(row0, col0);
                    api->requestFocus();
                }
            });
            statusMessage_ = "Jumped to " + resolved.filename().string() + ":" + std::to_string(d.line);
        }
        ImGui::PopStyleColor();
    }

    ImGui::Separator();
    const auto snaps = preservation_.listSnapshots();
    ImGui::Text("Preservation WAL Snapshots (%zu)", snaps.size());
    for (const auto& s : snaps) {
        ImGui::Text("#%llu [%s] %s (%llu B)",
                    static_cast<unsigned long long>(s.id),
                    s.reason.c_str(),
                    s.sourcePath.c_str(),
                    static_cast<unsigned long long>(s.sizeBytes));
    }

    (void)workbench_;
    ImGui::End();
}

void IdePanels::renderDebugPanel() {
    ImGui::SetNextWindowPos(ImVec2(800.0f, 76.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(460.0f, 360.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Debug (lldb-dap)", &showDebug)) {
        ImGui::End();
        return;
    }

    if (!toolchain_.lldbDap.found) {
        ImGui::TextColored(ImVec4(0.95f, 0.70f, 0.25f, 1.0f),
                           "lldb-dap not found. Install LLVM to enable debugging.");
    } else {
        ImGui::Text("Adapter: %s", toolchain_.lldbDap.path.generic_string().c_str());
        if (!dap_.isRunning()) {
            if (ImGui::Button("Start lldb-dap")) {
                if (dap_.launchAdapter(toolchain_.lldbDap.path.string())) {
                    dap_.initialize();
                } else {
                    statusMessage_ = dap_.lastError();
                }
            }
        } else {
            if (ImGui::Button("Disconnect")) {
                dap_.disconnect(true);
                dap_.stopAdapter();
            }
        }
    }

    ImGui::Separator();
    std::vector<std::string> evSnapshot;
    {
        std::lock_guard<std::mutex> lock(dapEventsMutex_);
        evSnapshot = dapEvents_;
    }
    for (const auto& ev : evSnapshot) {
        ImGui::TextUnformatted(ev.c_str());
    }

    ImGui::End();
}

void IdePanels::renderToolchainPanel() {
    ImGui::SetNextWindowPos(ImVec2(460.0f, 76.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(560.0f, 440.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Toolchain Status", &showToolchain)) {
        ImGui::End();
        return;
    }

    if (ImGui::Button("Refresh")) {
        refreshToolchain();
    }
    ImGui::Separator();
    for (const auto& t : toolchain_.all()) {
        if (t.found) {
            ImGui::TextColored(ImVec4(0.35f, 0.90f, 0.45f, 1.0f), "[OK] %s: %s",
                               t.displayName.c_str(), t.path.generic_string().c_str());
        } else {
            ImGui::TextColored(ImVec4(0.95f, 0.55f, 0.35f, 1.0f), "[MISSING] %s",
                               t.displayName.c_str());
        }
    }

    ImGui::End();
}

} // namespace zd::ui
