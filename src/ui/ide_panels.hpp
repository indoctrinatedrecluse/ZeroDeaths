// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "ai/acp_session.hpp"
#include "ai/mcp_router.hpp"
#include "ai/model_router.hpp"
#include "build/cmake_project_provider.hpp"
#include "debug/dap_client.hpp"
#include "ext/plugin_registry.hpp"
#include "lsp/clangd_bridge.hpp"
#include "intel/ast_grep_client.hpp"
#include "intel/scip_index.hpp"
#include "preservation/preservation_service.hpp"
#include "process/session_manager.hpp"
#include "ui/ai_agent_panel.hpp"
#include "ui/extras_panel.hpp"
#include "ui/quality_intel_panel.hpp"
#include "ui/vcs_studio_panel.hpp"
#include "vcs/workspace_manager.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

class Workbench;

namespace zd::ui {

/// Dockable Phase 1 IDE panels layered cleanly alongside Ned's Workbench.
class IdePanels {
  public:
    IdePanels(Workbench& workbench,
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
              zd::ext::PluginRegistry& plugins);

    void setWorkspaceRoot(const std::filesystem::path& root);
    void refreshToolchain();
    void render();

    bool showBuild = true;
    bool showSessions = true;
    bool showDiagnostics = false;
    bool showDebug = false;
    bool showToolchain = false;

  private:
    void renderMenuBar();
    void renderBuildPanel();
    void renderSessionsPanel();
    void renderDiagnosticsPanel();
    void renderDebugPanel();
    void renderToolchainPanel();

    Workbench& workbench_;
    zd::process::SessionManager& sessions_;
    zd::build::CMakeProjectProvider& cmake_;
    zd::preservation::PreservationService& preservation_;
    zd::debug::DapClient& dap_;
    zd::vcs::WorkspaceManager& vcs_;
    VcsStudioPanel vcsPanel_;
    zd::intel::AstGrepClient& astGrep_;
    QualityIntelPanel qualityPanel_;
    AiAgentPanel aiPanel_;
    ExtrasPanel extrasPanel_;

    std::filesystem::path workspaceRoot_;
    zd::lsp::ToolchainReport toolchain_;
    int selectedPresetIndex_ = 0;
    int selectedTargetIndex_ = 0;
    std::uint64_t selectedSessionId_ = 0;
    char sessionInputBuf_[512]{};
    std::string statusMessage_;
    std::vector<std::string> dapEvents_;
};

} // namespace zd::ui
